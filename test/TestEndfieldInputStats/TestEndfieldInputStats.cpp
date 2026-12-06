// TestEndfieldInputStats.cpp : isolated checks for the privacy-preserving
// aggregate input statistics core.
//
// The test never touches the registry, the real EndfieldIME profile or a
// service. All state lives in the directory passed as the first argument (or a
// C:\b fallback) and is removed at the end. It exercises numeric-only input,
// idle cutoff, fixed 60 s peak speed, retry semantics, cross-midnight
// attribution, reload, malformed/newer preservation, user-directory moves,
// bounded retention, threaded use and multi-process merges.

#include <windows.h>

#include <EndfieldCommitCount.h>
#include <EndfieldInputStats.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using weasel::endfield::InputStatsSnapshot;
using weasel::endfield::InputStatsStore;
using weasel::endfield::InputStatsSummary;
namespace stats = weasel::endfield;

namespace {

fs::path g_root;
int g_total = 0;
int g_failed = 0;

void CheckImpl(bool ok, const char* expr, int line) {
  ++g_total;
  if (ok) {
    std::cout << "[PASS] " << expr << "  (line " << line << ")\n";
  } else {
    ++g_failed;
    std::cout << "[FAIL] " << expr << "  (line " << line << ")\n";
  }
}

void CheckEqImpl(long long actual, long long expected, const char* expr,
                 int line) {
  ++g_total;
  if (actual == expected) {
    std::cout << "[PASS] " << expr << " == " << expected << "  (line "
              << line << ")\n";
  } else {
    ++g_failed;
    std::cout << "[FAIL] " << expr << " expected " << expected << " but got "
              << actual << "  (line " << line << ")\n";
  }
}

void CheckNearImpl(double actual, double expected, double tolerance,
                   const char* expr, int line) {
  ++g_total;
  if (std::fabs(actual - expected) <= tolerance) {
    std::cout << "[PASS] " << expr << " ~= " << expected << "  (line "
              << line << ")\n";
  } else {
    ++g_failed;
    std::cout << "[FAIL] " << expr << " expected " << expected << " but got "
              << actual << "  (line " << line << ")\n";
  }
}

#define CHECK(expr) CheckImpl((expr), #expr, __LINE__)
#define CHECK_EQ(actual, expected) \
  CheckEqImpl((long long)(actual), (long long)(expected), #actual, __LINE__)
#define CHECK_NEAR(actual, expected) \
  CheckNearImpl((actual), (expected), 1e-9, #actual, __LINE__)

fs::path CaseDir(const char* name) {
  return g_root / name;
}

bool PrepareDir(const fs::path& directory) {
  std::error_code ec;
  fs::remove_all(directory, ec);
  ec.clear();
  fs::create_directories(directory, ec);
  return !ec && fs::is_directory(directory);
}

std::string ReadBytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

void WriteBytes(const fs::path& path, std::string_view bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

bool IsAsciiStatsText(std::string_view text) {
  for (unsigned char character : text) {
    if (character == '\t' || character == '\n' || character == '\r')
      continue;
    if (character < 0x20 || character > 0x7E)
      return false;
  }
  return true;
}

std::size_t CountSubstring(std::string_view text, std::string_view needle) {
  std::size_t count = 0;
  std::size_t position = 0;
  while ((position = text.find(needle, position)) != std::string_view::npos) {
    ++count;
    position += needle.size();
  }
  return count;
}

std::string NextDay(std::string day) {
  int year = std::stoi(day.substr(0, 4));
  int month = std::stoi(day.substr(5, 2));
  int day_of_month = std::stoi(day.substr(8, 2));
  static const int kMonthDays[12] = {31, 28, 31, 30, 31, 30,
                                     31, 31, 30, 31, 30, 31};
  int limit = kMonthDays[month - 1];
  if (month == 2 &&
      ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
    limit = 29;
  ++day_of_month;
  if (day_of_month > limit) {
    day_of_month = 1;
    ++month;
    if (month > 12) {
      month = 1;
      ++year;
    }
  }
  char buffer[11] = {};
  std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", year, month,
                day_of_month);
  return std::string(buffer);
}

std::string DateAt(std::size_t index) {
  std::string day = "2000-01-01";
  for (std::size_t i = 0; i < index; ++i)
    day = NextDay(day);
  return day;
}

std::wstring ExecutablePath() {
  std::wstring buffer(32768, L'\0');
  const DWORD length = GetModuleFileNameW(
      nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || length >= buffer.size())
    return {};
  buffer.resize(length);
  return buffer;
}

// Worker used by the multi-process concurrency test.
int WorkerMain(int argc, wchar_t** argv) {
  if (argc != 5)
    return 2;
  const fs::path directory(argv[2]);
  const unsigned iterations =
      static_cast<unsigned>(wcstoul(argv[3], nullptr, 10));
  const std::uint64_t characters = wcstoul(argv[4], nullptr, 10);
  const std::string day = "2026-12-05";
  InputStatsStore store(directory);
  std::string error;
  if (!store.Load(&error))
    return 10;
  for (unsigned i = 0; i < iterations; ++i) {
    const std::uint64_t tick = static_cast<std::uint64_t>(i) * 20;
    if (!store.RecordCommit(characters, tick, day,
                            static_cast<std::uint64_t>(i) + 1))
      return 11;
    if (!store.RecordKey(false, tick, day,
                         100000 + static_cast<std::uint64_t>(i)))
      return 11;
  }
  if (!store.Flush(&error))
    return 12;
  return 0;
}

// ---------------------------------------------------------------------------
// 1. Date labels are the only free-form input, and they are calendar-checked.
// ---------------------------------------------------------------------------
void TestDayValidation() {
  std::cout << "-- day validation --\n";
  CHECK(stats::InputStatsIsValidDay("2026-12-05"));
  CHECK(stats::InputStatsIsValidDay("2024-02-29"));
  CHECK(stats::InputStatsIsValidDay("2000-02-29"));
  CHECK(!stats::InputStatsIsValidDay("1900-02-29"));
  CHECK(!stats::InputStatsIsValidDay("2023-02-29"));
  CHECK(!stats::InputStatsIsValidDay("2026-13-01"));
  CHECK(!stats::InputStatsIsValidDay("2026-00-01"));
  CHECK(!stats::InputStatsIsValidDay("2026-01-00"));
  CHECK(!stats::InputStatsIsValidDay("2026-01-32"));
  CHECK(!stats::InputStatsIsValidDay("2026-1-01"));
  CHECK(!stats::InputStatsIsValidDay("26-12-05"));
  CHECK(!stats::InputStatsIsValidDay("2026-12-05 "));
  CHECK(!stats::InputStatsIsValidDay("2026/12/05"));
  CHECK(!stats::InputStatsIsValidDay("2026-12-0a"));
  CHECK(!stats::InputStatsIsValidDay(""));
}

// ---------------------------------------------------------------------------
// 2. Counts, ratios, averages and numeric Unicode batches.
// ---------------------------------------------------------------------------
void TestCountsAndRates() {
  std::cout << "-- counts / rates --\n";
  const fs::path directory = CaseDir("counts");
  CHECK(PrepareDir(directory));
  const std::string day = "2026-12-05";

  InputStatsStore store(directory);
  std::string error;
  CHECK(store.Load(&error));
  CHECK(!store.read_only());
  CHECK(!fs::exists(store.path()));
  CHECK(!fs::exists(fs::path(store.path().native() + L".lock")));

  CHECK(store.RecordKey(false, 0, day));
  CHECK(store.RecordKey(true, 1000, day));
  CHECK(store.RecordCommit(100, 3000, day));  // active 3000 ms
  CHECK(store.RecordCommit(2, 8001, day));    // 5001 ms gap is idle
  // Numeric Unicode scalar count: an astral character is supplied as one.
  CHECK(store.RecordCommit(1, 8002, day));

  InputStatsSummary day_summary = store.SummaryForDay(day);
  CHECK_EQ(day_summary.candidate_characters, 103);
  CHECK_EQ(day_summary.processed_keydowns, 2);
  CHECK_EQ(day_summary.delete_keydowns, 1);
  CHECK_EQ(day_summary.active_milliseconds, 3001);
  CHECK_EQ(day_summary.peak_characters_per_minute, 103);
  CHECK_NEAR(stats::InputStatsAverageCharsPerMinute(day_summary),
             103.0 * 60000.0 / 3001.0);
  CHECK_NEAR(stats::InputStatsDeleteKeyRatio(day_summary), 0.5);

  InputStatsSummary lifetime = store.LifetimeSummary();
  CHECK_EQ(lifetime.candidate_characters, 103);
  CHECK_EQ(lifetime.processed_keydowns, 2);
  CHECK_EQ(lifetime.delete_keydowns, 1);
  CHECK_NEAR(stats::InputStatsDeleteKeyRatio(lifetime), 0.5);

  InputStatsSummary missing = store.SummaryForDay("2026-12-06");
  CHECK(missing.day == "2026-12-06");
  CHECK_EQ(missing.candidate_characters, 0);
  CHECK_EQ(missing.processed_keydowns, 0);
  CHECK(missing.active_milliseconds == 0);

  InputStatsSummary invalid = store.SummaryForDay("2026-12-32");
  CHECK(invalid.day.empty());
  CHECK_EQ(invalid.candidate_characters, 0);

  // A zero-character commit is a true no-op and does not advance the idle
  // interval clock.
  CHECK(store.RecordCommit(0, 50000, day));
  CHECK(store.RecordKey(false, 9000, day));  // 999 ms after 8002
  CHECK_EQ(store.SummaryForDay(day).active_milliseconds, 3999);
  CHECK_EQ(store.SummaryForDay(day).candidate_characters, 103);

  // Invalid labels are rejected without becoming an event or moving timers.
  const std::uint64_t before = store.SummaryForDay(day).processed_keydowns;
  CHECK(!store.RecordKey(false, 60000, "2026-02-30"));
  CHECK(!store.RecordCommit(5, 60000, "2026-13-01"));
  CHECK_EQ(store.SummaryForDay(day).processed_keydowns, before);
  CHECK_EQ(store.SummaryForDay(day).candidate_characters, 103);
  CHECK(!store.last_error().empty());

  // A valid call clears the diagnostic error again.
  CHECK(store.RecordKey(false, 9100, day));
  CHECK(store.last_error().empty());

  CHECK_EQ(store.LifetimeSummary().processed_keydowns, 4);
  CHECK_EQ(store.LifetimeSummary().delete_keydowns, 1);
  CHECK_NEAR(stats::InputStatsDeleteKeyRatio(store.LifetimeSummary()), 0.25);
}

// ---------------------------------------------------------------------------
// 3. Idle cutoff and the fixed 60 s peak speed (no instantaneous spike).
// ---------------------------------------------------------------------------
void TestIdleAndPeak() {
  std::cout << "-- idle / peak --\n";
  const std::string day = "2026-12-05";

  const fs::path peak_directory = CaseDir("peak");
  CHECK(PrepareDir(peak_directory));
  {
    InputStatsStore store(peak_directory);
    std::string error;
    CHECK(store.Load(&error));

    // One character in a 60 s window is 1 cpm, not 6000 cpm.
    CHECK(store.RecordCommit(1, 0, day));
    CHECK_EQ(store.SummaryForDay(day).peak_characters_per_minute, 1);
    CHECK(store.RecordCommit(100, 1000, day));
    CHECK_EQ(store.SummaryForDay(day).peak_characters_per_minute, 101);
    CHECK(store.RecordCommit(1, 61000, day));
    CHECK_EQ(store.SummaryForDay(day).peak_characters_per_minute, 101);
  }

  const fs::path idle_directory = CaseDir("idle");
  CHECK(PrepareDir(idle_directory));
  {
    InputStatsStore store(idle_directory);
    std::string error;
    CHECK(store.Load(&error));

    CHECK(store.RecordKey(false, 0, day));
    CHECK(store.RecordKey(false, 5000, day));    // exactly 5 s: active
    CHECK(store.RecordKey(false, 10001, day));   // 5001 ms: idle
    CHECK(store.RecordKey(false, 10002, day));   // 1 ms: active
    CHECK(store.RecordKey(false, 15002, day));   // exactly 5 s: active
    CHECK_EQ(store.SummaryForDay(day).active_milliseconds, 10001);

    // A backward tick contributes no interval and does not move the watermark
    // backwards; a later monotonic tick resumes normal accounting.
    CHECK(store.RecordKey(false, 1000, day));
    CHECK_EQ(store.SummaryForDay(day).active_milliseconds, 10001);
    CHECK(store.RecordKey(false, 2000, day));
    CHECK_EQ(store.SummaryForDay(day).active_milliseconds, 10001);
    CHECK(store.RecordKey(false, 20002, day));  // 5000 ms after 15002
    CHECK_EQ(store.SummaryForDay(day).active_milliseconds, 15001);
  }
}

// ---------------------------------------------------------------------------
// 4. Retry semantics: 0 never dedupes; a reused non-zero id does.
// ---------------------------------------------------------------------------
void TestRetrySemantics() {
  std::cout << "-- retry semantics --\n";
  const fs::path directory = CaseDir("retry");
  CHECK(PrepareDir(directory));
  const std::string day = "2026-12-05";
  InputStatsStore store(directory);
  std::string error;
  CHECK(store.Load(&error));

  // Two legitimate events sharing tick, kind, count and day must both record.
  CHECK(store.RecordCommit(1, 7, day, 0));
  CHECK(store.RecordCommit(1, 7, day, 0));
  CHECK(store.RecordKey(false, 8, day, 0));
  CHECK(store.RecordKey(false, 8, day, 0));
  CHECK_EQ(store.SummaryForDay(day).candidate_characters, 2);
  CHECK_EQ(store.SummaryForDay(day).processed_keydowns, 2);
  CHECK_EQ(store.SummaryForDay(day).peak_characters_per_minute, 2);

  // A retry that reuses a non-zero id is ignored.
  CHECK(store.RecordCommit(5, 9, day, 42));
  CHECK(store.RecordCommit(5, 9, day, 42));
  CHECK_EQ(store.SummaryForDay(day).candidate_characters, 7);
  CHECK(store.RecordKey(true, 10, day, 43));
  CHECK(store.RecordKey(true, 10, day, 43));
  CHECK_EQ(store.SummaryForDay(day).processed_keydowns, 3);
  CHECK_EQ(store.SummaryForDay(day).delete_keydowns, 1);

  // A new id with an identical payload still records.
  CHECK(store.RecordCommit(5, 9, day, 44));
  CHECK_EQ(store.SummaryForDay(day).candidate_characters, 12);
}

// ---------------------------------------------------------------------------
// 5. Cross-midnight attribution uses the supplied day of the later event.
// ---------------------------------------------------------------------------
void TestCrossDayAttribution() {
  std::cout << "-- cross-day attribution --\n";
  const fs::path directory = CaseDir("cross-day");
  CHECK(PrepareDir(directory));
  const std::string first = "2026-12-05";
  const std::string second = "2026-12-06";
  InputStatsStore store(directory);
  std::string error;
  CHECK(store.Load(&error));

  CHECK(store.RecordKey(false, 1000, first));
  CHECK(store.RecordCommit(2, 2000, second));  // 1 s after midnight
  CHECK(store.RecordKey(true, 3000, second));

  const InputStatsSummary a = store.SummaryForDay(first);
  const InputStatsSummary b = store.SummaryForDay(second);
  CHECK_EQ(a.processed_keydowns, 1);
  CHECK_EQ(a.candidate_characters, 0);
  CHECK_EQ(a.active_milliseconds, 0);
  CHECK_EQ(b.processed_keydowns, 1);
  CHECK_EQ(b.delete_keydowns, 1);
  CHECK_EQ(b.candidate_characters, 2);
  CHECK_EQ(b.active_milliseconds, 2000);
  CHECK_EQ(store.LifetimeSummary().active_milliseconds, 2000);
  CHECK_EQ(store.LifetimeSummary().processed_keydowns, 2);

  const InputStatsSnapshot snapshot = store.Snapshot();
  CHECK_EQ(snapshot.days.size(), 2);
  CHECK(snapshot.days[0].day == first);
  CHECK(snapshot.days[1].day == second);
}

// ---------------------------------------------------------------------------
// 6. Persistence: bounded versioned ASCII TSV, reload and no hidden text.
// ---------------------------------------------------------------------------
void TestPersistenceReload() {
  std::cout << "-- persistence / reload --\n";
  const fs::path directory = CaseDir("persist");
  CHECK(PrepareDir(directory));
  const std::string day = "2026-12-05";
  {
    InputStatsStore store(directory);
    std::string error;
    CHECK(store.Load(&error));
    CHECK(store.RecordKey(false, 0, day));
    CHECK(store.RecordKey(true, 1000, day));
    CHECK(store.RecordCommit(6, 2000, day));
    CHECK(store.RecordCommit(2, 9000, day));  // 7000 ms idle
    CHECK(!fs::exists(store.path()));
    CHECK_EQ(store.Snapshot().lifetime.candidate_characters, 8);
    CHECK(store.Flush(&error));
    CHECK(fs::exists(store.path()));
    CHECK_EQ(store.Snapshot().lifetime.candidate_characters, 8);
  }

  const std::string text = ReadBytes(InputStatsStore::FilePathForDirectory(
      directory));
  CHECK(IsAsciiStatsText(text));
  CHECK(text.find("version\t2\n") != std::string::npos);
  CHECK(text.find("lifetime\t8\t0\t2\t1\t2000\t8\n") != std::string::npos);
  CHECK(text.find("day\t2026-12-05\t8\t0\t2\t1\t2000\t8\n") !=
        std::string::npos);
  CHECK_EQ(CountSubstring(text, "\nday\t"), 1);
  CHECK_EQ(CountSubstring(text, "version\t"), 1);
  CHECK_EQ(CountSubstring(text, "lifetime\t"), 1);
  CHECK(text.find(".tmp-") == std::string::npos);
  bool no_temporary_file = true;
  for (const auto& entry : fs::directory_iterator(directory)) {
    if (entry.path().filename().wstring().find(L".tmp-") !=
        std::wstring::npos)
      no_temporary_file = false;
  }
  CHECK(no_temporary_file);

  {
    InputStatsStore reopened(directory);
    std::string error;
    CHECK(reopened.Load(&error));
    CHECK(!reopened.read_only());
    const InputStatsSummary lifetime = reopened.LifetimeSummary();
    CHECK_EQ(lifetime.candidate_characters, 8);
    CHECK_EQ(lifetime.processed_keydowns, 2);
    CHECK_EQ(lifetime.delete_keydowns, 1);
    CHECK_EQ(lifetime.active_milliseconds, 2000);
    CHECK_EQ(lifetime.peak_characters_per_minute, 8);
    CHECK_EQ(reopened.Snapshot().days.size(), 1);

    CHECK(reopened.RecordCommit(4, 9500, day));
    CHECK(reopened.Flush(&error));
  }

  {
    InputStatsStore reopened(directory);
    std::string error;
    CHECK(reopened.Load(&error));
    CHECK_EQ(reopened.LifetimeSummary().candidate_characters, 12);
    CHECK_EQ(reopened.SummaryForDay(day).candidate_characters, 12);
  }

  // A Load refresh sees another store's committed merge without double count.
  const fs::path merge_dir = CaseDir("persist-merge");
  CHECK(PrepareDir(merge_dir));
  {
    InputStatsStore a(merge_dir);
    InputStatsStore b(merge_dir);
    std::string error;
    CHECK(a.Load(&error));
    CHECK(b.Load(&error));
    CHECK(a.RecordCommit(2, 0, day));
    CHECK(a.Flush(&error));
    CHECK(b.Load(&error));
    CHECK_EQ(b.LifetimeSummary().candidate_characters, 2);
    CHECK(b.RecordCommit(3, 100, day));
    CHECK(b.Flush(&error));
    CHECK(a.Load(&error));
    CHECK_EQ(a.LifetimeSummary().candidate_characters, 5);
    CHECK_EQ(a.SummaryForDay(day).candidate_characters, 5);
  }

  // A pending delta survives an explicit Load that refreshes the base.
  const fs::path pending_dir = CaseDir("persist-pending");
  CHECK(PrepareDir(pending_dir));
  {
    InputStatsStore store(pending_dir);
    std::string error;
    CHECK(store.Load(&error));
    CHECK(store.RecordCommit(4, 0, day));
    CHECK(store.Load(&error));
    CHECK_EQ(store.LifetimeSummary().candidate_characters, 4);
    CHECK(store.Flush(&error));
    CHECK_EQ(store.LifetimeSummary().candidate_characters, 4);
  }
  {
    InputStatsStore store(pending_dir);
    std::string error;
    CHECK(store.Load(&error));
    CHECK_EQ(store.LifetimeSummary().candidate_characters, 4);
  }
}

// ---------------------------------------------------------------------------
// 7. Malformed and newer files are preserved and force read-only mode.
// ---------------------------------------------------------------------------
void TestInvalidFilePreservation() {
  std::cout << "-- malformed / newer preservation --\n";
  const std::string day = "2026-12-05";

  struct InvalidCase {
    const char* name;
    std::string bytes;
    bool newer;
  };
  const std::string valid_lifetime =
      "lifetime\t1\t1\t0\t1000\t1\n";
  const std::vector<InvalidCase> cases = {
      {"garbage", "this is not a stats file\n", false},
      {"empty", "", false},
      {"missing-lifetime", "version\t1\n", false},
      {"unknown-row", "version\t1\n" + valid_lifetime + "bogus\t1\n", false},
      {"bad-day", "version\t1\n" + valid_lifetime +
                       "day\t2026-02-30\t1\t0\t0\t0\t1\n",
       false},
      {"delete-over-keys", "version\t1\nlifetime\t1\t0\t1\t0\t0\n", false},
      {"bad-number", "version\t1\n" + valid_lifetime +
                          "day\t2026-12-05\tx\t0\t0\t0\t0\n",
       false},
      {"newer", "version\t999\n" + valid_lifetime, true},
  };

  for (const InvalidCase& test : cases) {
    const fs::path directory = CaseDir((std::string("invalid-") + test.name)
                                           .c_str());
    CHECK(PrepareDir(directory));
    const fs::path file = InputStatsStore::FilePathForDirectory(directory);
    WriteBytes(file, test.bytes);
    const std::string before = ReadBytes(file);
    {
      InputStatsStore store(directory);
      std::string error;
      CHECK(!store.Load(&error));
      CHECK(!error.empty());
      CHECK(store.read_only());
      CHECK(!store.last_error().empty());
      CHECK(!store.RecordKey(false, 0, day));
      CHECK(!store.RecordCommit(1, 0, day));
      CHECK(!store.Flush(&error));
      CHECK(!store.RecordKey(false, 0, day));
    }
    CHECK(ReadBytes(file) == before);
    if (test.newer) {
      CHECK(ReadBytes(file).find("version\t999") != std::string::npos);
    }
  }

  // BOM and CRLF are accepted, and a later successful Load clears read-only.
  const fs::path recover_dir = CaseDir("invalid-recover");
  CHECK(PrepareDir(recover_dir));
  const fs::path recover_file =
      InputStatsStore::FilePathForDirectory(recover_dir);
  std::string good = "version\t1\nlifetime\t2\t1\t0\t100\t2\n" +
                     std::string("day\t2026-12-05\t2\t1\t0\t100\t2\n");
  WriteBytes(recover_file, "garbage\n");
  {
    InputStatsStore store(recover_dir);
    CHECK(store.read_only());
    WriteBytes(recover_file, "\xEF\xBB\xBF" + good);
    std::string error;
    CHECK(store.Load(&error));
    CHECK(!store.read_only());
    CHECK_EQ(store.LifetimeSummary().candidate_characters, 2);
  }

  std::string crlf;
  for (char character : good) {
    if (character == '\n')
      crlf += "\r\n";
    else
      crlf += character;
  }
  WriteBytes(recover_file, crlf);
  {
    InputStatsStore store(recover_dir);
    std::string error;
    CHECK(store.Load(&error));
    CHECK_EQ(store.LifetimeSummary().processed_keydowns, 1);
  }
}

// ---------------------------------------------------------------------------
// 8. A failed flush keeps pending deltas; a retry merges them exactly once.
// ---------------------------------------------------------------------------
void TestFlushRetryAfterCorruption() {
  std::cout << "-- failed flush / retry --\n";
  const fs::path directory = CaseDir("flush-retry");
  CHECK(PrepareDir(directory));
  const std::string day = "2026-12-05";
  InputStatsStore store(directory);
  std::string error;
  CHECK(store.Load(&error));
  CHECK(store.RecordCommit(2, 0, day));
  CHECK(store.Flush(&error));
  const std::string valid_bytes = ReadBytes(store.path());
  CHECK(!valid_bytes.empty());

  CHECK(store.RecordCommit(3, 100, day));
  WriteBytes(store.path(), "corrupted externally\n");
  const std::string corrupted = ReadBytes(store.path());
  CHECK(!store.Flush(&error));
  CHECK(store.read_only());
  CHECK(!error.empty());
  CHECK(ReadBytes(store.path()) == corrupted);

  // Repair the file; Flush itself recovers (no separate Load required) and
  // merges the retained delta once: 2 + 3 = 5, never 8.
  WriteBytes(store.path(), valid_bytes);
  CHECK(store.Flush(&error));
  CHECK(!store.read_only());
  CHECK_EQ(store.LifetimeSummary().candidate_characters, 5);

  {
    InputStatsStore reopened(directory);
    std::string load_error;
    CHECK(reopened.Load(&load_error));
    CHECK_EQ(reopened.LifetimeSummary().candidate_characters, 5);
  }
}

// ---------------------------------------------------------------------------
// 9. Aggregate data follows a moved user directory.
// ---------------------------------------------------------------------------
void TestUserDirectoryMove() {
  std::cout << "-- user directory move --\n";
  const fs::path source = CaseDir("move-source");
  const fs::path moved = CaseDir("move-target");
  CHECK(PrepareDir(source));
  std::string error;
  {
    InputStatsStore store(source);
    CHECK(store.Load(&error));
    CHECK(store.RecordCommit(7, 0, "2026-12-05"));
    CHECK(store.Flush(&error));
  }
  std::error_code ec;
  fs::rename(source, moved, ec);
  CHECK(!ec);
  CHECK(fs::exists(InputStatsStore::FilePathForDirectory(moved)));
  {
    InputStatsStore store(moved);
    CHECK(store.Load(&error));
    CHECK_EQ(store.LifetimeSummary().candidate_characters, 7);
  }
}

// ---------------------------------------------------------------------------
// 10. Bounded day retention with lifetime totals preserved.
// ---------------------------------------------------------------------------
void TestBoundedRetention() {
  std::cout << "-- bounded retention --\n";
  const fs::path directory = CaseDir("bounded");
  CHECK(PrepareDir(directory));
  const std::size_t total =
      weasel::endfield::kInputStatsRetainedDays + 4;
  std::string day = "2000-01-01";
  {
    InputStatsStore store(directory);
    std::string error;
    CHECK(store.Load(&error));
    bool all_recorded = true;
    for (std::size_t i = 0; i < total; ++i) {
      if (!store.RecordCommit(1, 0, day,
                              static_cast<std::uint64_t>(i) + 1))
        all_recorded = false;
      day = NextDay(day);
    }
    CHECK(all_recorded);
    CHECK(store.Flush(&error));
  }
  const std::string text =
      ReadBytes(InputStatsStore::FilePathForDirectory(directory));
  CHECK(text.size() < weasel::endfield::kInputStatsMaxFileBytes);
  CHECK_EQ(CountSubstring(text, "\nday\t"),
           weasel::endfield::kInputStatsRetainedDays);
  {
    InputStatsStore store(directory);
    std::string error;
    CHECK(store.Load(&error));
    const InputStatsSnapshot snapshot = store.Snapshot();
    CHECK_EQ(snapshot.days.size(),
             weasel::endfield::kInputStatsRetainedDays);
    CHECK_EQ(snapshot.lifetime.candidate_characters, total);
    CHECK(snapshot.days.front().day == DateAt(total -
                                               weasel::endfield
                                                   ::kInputStatsRetainedDays));
    CHECK(snapshot.days.back().day == DateAt(total - 1));
  }
}

// ---------------------------------------------------------------------------
// 11. Recording is thread-safe and the state mutex is not held during flush.
// ---------------------------------------------------------------------------
void TestSharedStoreThreads() {
  std::cout << "-- shared-store threads --\n";
  const fs::path directory = CaseDir("threads-shared");
  CHECK(PrepareDir(directory));
  const std::string day = "2026-12-05";
  InputStatsStore store(directory);
  std::string error;
  CHECK(store.Load(&error));

  constexpr int kThreads = 4;
  constexpr unsigned kIterations = 50;
  std::atomic<bool> start{false};
  std::atomic<int> failures{0};
  std::atomic<std::uint64_t> tick{0};
  std::vector<std::thread> threads;
  for (int thread = 0; thread < kThreads; ++thread) {
    threads.emplace_back([&, thread]() {
      while (!start.load())
        std::this_thread::yield();
      try {
        for (unsigned i = 0; i < kIterations; ++i) {
          const std::uint64_t event_tick = tick.fetch_add(5);
          const std::uint64_t base =
              static_cast<std::uint64_t>(thread) * 100000;
          if (!store.RecordCommit(1, event_tick, day, base + i + 1))
            failures.fetch_add(1);
          if (!store.RecordKey(false, event_tick, day, base + 50000 + i))
            failures.fetch_add(1);
        }
      } catch (...) {
        failures.fetch_add(1);
      }
    });
  }
  start.store(true);
  for (auto& thread : threads)
    thread.join();
  CHECK_EQ(failures.load(), 0);
  CHECK(store.Flush(&error));
  const InputStatsSummary lifetime = store.LifetimeSummary();
  CHECK_EQ(lifetime.candidate_characters, kThreads * kIterations);
  CHECK_EQ(lifetime.processed_keydowns, kThreads * kIterations);
  CHECK_EQ(lifetime.delete_keydowns, 0);
  CHECK_EQ(lifetime.peak_characters_per_minute, kThreads * kIterations);
}

void TestIndependentStoreThreads() {
  std::cout << "-- independent-store threads --\n";
  const fs::path directory = CaseDir("threads-independent");
  CHECK(PrepareDir(directory));
  const std::string day = "2026-12-05";
  constexpr int kThreads = 6;
  constexpr unsigned kIterations = 100;
  std::atomic<bool> start{false};
  std::atomic<int> failures{0};
  std::vector<std::thread> threads;
  for (int thread = 0; thread < kThreads; ++thread) {
    threads.emplace_back([&, thread]() {
      while (!start.load())
        std::this_thread::yield();
      try {
        InputStatsStore store(directory);
        std::string error;
        if (!store.Load(&error)) {
          failures.fetch_add(1);
          return;
        }
        for (unsigned i = 0; i < kIterations; ++i) {
          const std::uint64_t id =
              static_cast<std::uint64_t>(thread) * 100000 + i + 1;
          if (!store.RecordCommit(1, static_cast<std::uint64_t>(i) * 20,
                                  day, id))
            failures.fetch_add(1);
          if (!store.RecordKey(false, static_cast<std::uint64_t>(i) * 20,
                               day, id + 50000))
            failures.fetch_add(1);
        }
        if (!store.Flush(&error))
          failures.fetch_add(1);
      } catch (...) {
        failures.fetch_add(1);
      }
    });
  }
  start.store(true);
  for (auto& thread : threads)
    thread.join();
  CHECK_EQ(failures.load(), 0);

  {
    InputStatsStore store(directory);
    std::string error;
    CHECK(store.Load(&error));
    const InputStatsSummary lifetime = store.LifetimeSummary();
    CHECK_EQ(lifetime.candidate_characters, kThreads * kIterations);
    CHECK_EQ(lifetime.processed_keydowns, kThreads * kIterations);
    CHECK_EQ(lifetime.peak_characters_per_minute, kIterations);
  }
}

// ---------------------------------------------------------------------------
// 12. Concurrent record, snapshot and flush on one store.
// ---------------------------------------------------------------------------
void TestConcurrentFlushAndRecord() {
  std::cout << "-- concurrent flush/record --\n";
  const fs::path directory = CaseDir("flush-record-race");
  CHECK(PrepareDir(directory));
  const std::string day = "2026-12-05";
  InputStatsStore store(directory);
  std::string error;
  CHECK(store.Load(&error));

  constexpr int kWriters = 2;
  constexpr unsigned kWrites = 200;
  std::atomic<bool> start{false};
  std::atomic<int> failures{0};
  std::atomic<std::uint64_t> tick{0};
  std::vector<std::thread> threads;
  for (int writer = 0; writer < kWriters; ++writer) {
    threads.emplace_back([&, writer]() {
      while (!start.load())
        std::this_thread::yield();
      try {
        for (unsigned i = 0; i < kWrites; ++i) {
          const std::uint64_t base =
              static_cast<std::uint64_t>(writer) * 100000;
          const std::uint64_t event_tick = tick.fetch_add(5);
          if (!store.RecordCommit(1, event_tick, day, base + i + 1))
            failures.fetch_add(1);
          if (!store.RecordKey(false, event_tick, day, base + 50000 + i))
            failures.fetch_add(1);
        }
      } catch (...) {
        failures.fetch_add(1);
      }
    });
  }
  threads.emplace_back([&]() {
    while (!start.load())
      std::this_thread::yield();
    try {
      for (unsigned i = 0; i < 100; ++i) {
        std::string flush_error;
        if (!store.Flush(&flush_error))
          failures.fetch_add(1);
        std::this_thread::yield();
      }
    } catch (...) {
      failures.fetch_add(1);
    }
  });
  threads.emplace_back([&]() {
    while (!start.load())
      std::this_thread::yield();
    try {
      for (unsigned i = 0; i < 200; ++i) {
        const InputStatsSummary lifetime = store.LifetimeSummary();
        (void)lifetime;
        const InputStatsSnapshot snapshot = store.Snapshot();
        (void)snapshot;
        std::this_thread::yield();
      }
    } catch (...) {
      failures.fetch_add(1);
    }
  });

  start.store(true);
  for (auto& thread : threads)
    thread.join();
  CHECK_EQ(failures.load(), 0);
  CHECK(store.Flush(&error));
  const InputStatsSummary lifetime = store.LifetimeSummary();
  CHECK_EQ(lifetime.candidate_characters, kWriters * kWrites);
  CHECK_EQ(lifetime.processed_keydowns, kWriters * kWrites);
  CHECK_EQ(lifetime.peak_characters_per_minute, kWriters * kWrites);
}

// ---------------------------------------------------------------------------
// 13. Atomic cross-process merging.
// ---------------------------------------------------------------------------
void TestMultiProcess() {
  std::cout << "-- multi-process merge --\n";
  const fs::path directory = CaseDir("multiprocess");
  CHECK(PrepareDir(directory));
  const std::wstring executable = ExecutablePath();
  CHECK(!executable.empty());

  constexpr int kProcesses = 4;
  constexpr unsigned kIterations = 50;
  constexpr unsigned kCharacters = 2;
  struct Child {
    PROCESS_INFORMATION process{};
    bool started = false;
  };
  std::vector<Child> children(kProcesses);
  for (int index = 0; index < kProcesses; ++index) {
    std::wstring command = L"\"" + executable + L"\" --worker \"" +
                           directory.wstring() + L"\" " +
                           std::to_wstring(kIterations) + L" " +
                           std::to_wstring(kCharacters);
    std::vector<wchar_t> command_line(command.begin(), command.end());
    command_line.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    if (CreateProcessW(nullptr, command_line.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                       &children[index].process)) {
      children[index].started = true;
    } else {
      CHECK(false);
    }
  }

  for (Child& child : children) {
    if (!child.started)
      continue;
    const DWORD wait = WaitForSingleObject(child.process.hProcess, 60000);
    CHECK_EQ(wait, WAIT_OBJECT_0);
    DWORD exit_code = 1;
    if (wait == WAIT_OBJECT_0)
      CHECK(GetExitCodeProcess(child.process.hProcess, &exit_code));
    CHECK_EQ(exit_code, 0);
    CloseHandle(child.process.hThread);
    CloseHandle(child.process.hProcess);
    child.started = false;
  }

  {
    InputStatsStore store(directory);
    std::string error;
    CHECK(store.Load(&error));
    const InputStatsSummary lifetime = store.LifetimeSummary();
    CHECK_EQ(lifetime.candidate_characters,
             kProcesses * kIterations * kCharacters);
    CHECK_EQ(lifetime.processed_keydowns, kProcesses * kIterations);
    CHECK_EQ(lifetime.active_milliseconds,
             kProcesses * (kIterations - 1) * 20);
    CHECK_EQ(lifetime.peak_characters_per_minute,
             kIterations * kCharacters);
  }
}

// ---------------------------------------------------------------------------
// 14. Raw keystroke ticks and replay ids are never persisted.
// ---------------------------------------------------------------------------
void TestNoRawIdentifiersStored() {
  std::cout << "-- no raw identifiers --\n";
  const fs::path directory = CaseDir("no-raw-ids");
  CHECK(PrepareDir(directory));
  const std::string day = "2026-12-05";
  const std::uint64_t unique_tick = 9876543210123ULL;
  const std::uint64_t unique_id = 998877665544ULL;
  {
    InputStatsStore store(directory);
    std::string error;
    CHECK(store.Load(&error));
    CHECK(store.RecordCommit(1, unique_tick, day, unique_id));
    CHECK(store.RecordKey(true, unique_tick + 1, day, unique_id + 1));
    CHECK(store.Flush(&error));
  }
  const std::string text =
      ReadBytes(InputStatsStore::FilePathForDirectory(directory));
  CHECK(IsAsciiStatsText(text));
  CHECK(text.find(std::to_string(unique_tick)) == std::string::npos);
  CHECK(text.find(std::to_string(unique_id)) == std::string::npos);
  CHECK(text.find("day\t2026-12-05\t1\t0\t1\t1\t1\t1\n") !=
        std::string::npos);
}

// ---------------------------------------------------------------------------
// 15. Explicit path validation and no registry/profile side effects.
// ---------------------------------------------------------------------------
void TestExplicitPaths() {
  std::cout << "-- explicit paths --\n";
  CHECK(InputStatsStore::FilePathForDirectory("").empty());

  const fs::path relative("relative-endfield-stats");
  InputStatsStore relative_store(relative);
  std::string error;
  CHECK(!relative_store.Load(&error));
  CHECK(!relative_store.RecordKey(false, 0, "2026-12-05"));
  CHECK(!relative_store.Flush(&error));

  const fs::path missing = CaseDir("missing-directory");
  std::error_code ec;
  fs::remove_all(missing, ec);
  InputStatsStore missing_store(missing);
  CHECK(!missing_store.Load(&error));
  CHECK(!missing_store.RecordCommit(1, 0, "2026-12-05"));
  CHECK(!missing_store.Flush(&error));
  CHECK(!fs::exists(missing));
}


// ---------------------------------------------------------------------------
// User-perceived characters (grapheme clusters) for submitted text. The count
// is what a candidate contributes, so combined emoji and variation selectors
// count as one while CJK characters and ASCII letters each count one.
// ---------------------------------------------------------------------------
void TestCommittedCharacterCounts() {
  std::cout << "-- committed character counts --\n";
  using weasel::endfield::CountCommittedCharacters;

  CHECK_EQ(CountCommittedCharacters(L""), 0);
  CHECK_EQ(CountCommittedCharacters(L"a"), 1);
  CHECK_EQ(CountCommittedCharacters(L"hello"), 5);
  CHECK_EQ(CountCommittedCharacters(L"Hello, world"), 12);
  CHECK_EQ(CountCommittedCharacters(L"\u5f00\u5fc3"), 2);        // 开心
  CHECK_EQ(CountCommittedCharacters(L"\u5f00\u5fc3\u4e86"), 3);  // 开心了
  CHECK_EQ(CountCommittedCharacters(L"\u4f60\u597dabc"), 5);      // 你好abc

  // Emoji with a variation selector: U+2764 U+FE0F.
  CHECK_EQ(CountCommittedCharacters(L"\u2764\uFE0F"), 1);
  // Emoji presentation plus skin-tone modifier: U+1F44D U+1F3FD.
  CHECK_EQ(CountCommittedCharacters(L"\U0001F44D\U0001F3FD"), 1);
  // ZWJ family: U+1F468 ZWJ U+1F469 ZWJ U+1F467 ZWJ U+1F466.
  CHECK_EQ(CountCommittedCharacters(
               L"\U0001F468\u200D\U0001F469\u200D\U0001F467\u200D\U0001F466"),
           1);
  // Regional-indicator flag pair: U+1F1E8 U+1F1F3.
  CHECK_EQ(CountCommittedCharacters(L"\U0001F1E8\U0001F1F3"), 1);
  // Keycap: '1' U+FE0F U+20E3.
  CHECK_EQ(CountCommittedCharacters(L"1\uFE0F\u20E3"), 1);
  // Two emoji stay two user-perceived characters.
  CHECK_EQ(CountCommittedCharacters(L"\U0001F600\U0001F601"), 2);
  // A combining acute accent stays inside one cluster.
  CHECK_EQ(CountCommittedCharacters(L"e\u0301"), 1);
}

// ---------------------------------------------------------------------------
// 18. Version 2 splits candidate-confirmed and direct output, and version 1
//     files stay readable with direct output defaulting to zero.
// ---------------------------------------------------------------------------
void TestCandidateDirectSplit() {
  std::cout << "-- candidate / direct split --\n";
  const std::string day = "2026-12-05";
  const fs::path directory = CaseDir("candidate-direct");
  CHECK(PrepareDir(directory));
  {
    InputStatsStore store(directory);
    std::string error;
    CHECK(store.Load(&error));
    CHECK(store.RecordCommit(3, 0, day));
    CHECK(store.RecordDirect(2, 1000, day));
    CHECK(store.RecordKey(false, 2000, day));
    const InputStatsSummary summary = store.SummaryForDay(day);
    CHECK_EQ(summary.candidate_characters, 3);
    CHECK_EQ(summary.direct_characters, 2);
    CHECK_EQ(stats::InputStatsInputCharacters(summary), 5);
    CHECK_NEAR(stats::InputStatsCandidateRatio(summary), 0.6);
    CHECK_NEAR(stats::InputStatsKeysPerCharacter(summary), 0.2);
    CHECK_NEAR(stats::InputStatsAverageCharsPerMinute(summary), 150.0);
    CHECK(store.Flush(&error));
  }
  const std::string text =
      ReadBytes(InputStatsStore::FilePathForDirectory(directory));
  CHECK(text.find("version\t2\n") != std::string::npos);
  CHECK(text.find("lifetime\t3\t2\t1\t0\t2000\t5\n") !=
        std::string::npos);
  CHECK(text.find("day\t2026-12-05\t3\t2\t1\t0\t2000\t5\n") !=
        std::string::npos);

  const fs::path legacy = CaseDir("legacy-v1");
  CHECK(PrepareDir(legacy));
  WriteBytes(InputStatsStore::FilePathForDirectory(legacy),
             "version\t1\n"
             "lifetime\t4\t2\t1\t1000\t4\n"
             "day\t2026-12-05\t4\t2\t1\t1000\t4\n");
  InputStatsStore legacy_store(legacy);
  std::string error;
  CHECK(legacy_store.Load(&error));
  const InputStatsSummary legacy_summary = legacy_store.SummaryForDay(day);
  CHECK_EQ(legacy_summary.candidate_characters, 4);
  CHECK_EQ(legacy_summary.direct_characters, 0);
  CHECK_EQ(legacy_store.LifetimeSummary().candidate_characters, 4);
}

void Run(const char* name, void (*test)()) {
  std::cout << "\n=== " << name << " ===\n";
  test();
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc >= 2 && std::wcscmp(argv[1], L"--worker") == 0)
    return WorkerMain(argc, argv);

  if (argc >= 2) {
    g_root = fs::path(argv[1]);
  } else {
    wchar_t buffer[64] = {};
    std::swprintf(buffer, 64, L"C:\\b\\endfield-input-stats-data-%lu",
                  static_cast<unsigned long>(GetCurrentProcessId()));
    g_root = fs::path(buffer);
  }
  g_root = fs::absolute(g_root).lexically_normal();
  std::error_code ec;
  fs::create_directories(g_root, ec);
  if (ec && !fs::is_directory(g_root)) {
    std::cout << "cannot create test root: " << ec.message() << "\n";
    return 2;
  }
  std::cout << "test root: " << g_root.string() << "\n";

  Run("committed character counts", TestCommittedCharacterCounts);
  Run("day validation", TestDayValidation);
  Run("counts and rates", TestCountsAndRates);
  Run("idle and peak", TestIdleAndPeak);
  Run("retry semantics", TestRetrySemantics);
  Run("cross-day attribution", TestCrossDayAttribution);
  Run("persistence and reload", TestPersistenceReload);
  Run("invalid file preservation", TestInvalidFilePreservation);
  Run("failed flush retry", TestFlushRetryAfterCorruption);
  Run("user directory move", TestUserDirectoryMove);
  Run("bounded retention", TestBoundedRetention);
  Run("shared-store threads", TestSharedStoreThreads);
  Run("independent-store threads", TestIndependentStoreThreads);
  Run("concurrent flush/record", TestConcurrentFlushAndRecord);
  Run("multi-process merge", TestMultiProcess);
  Run("no raw identifiers", TestNoRawIdentifiersStored);
  Run("explicit paths", TestExplicitPaths);
  Run("candidate / direct split", TestCandidateDirectSplit);

  std::cout << "\n"
            << (g_failed == 0 ? "ALL TESTS PASSED" : "TESTS FAILED") << ": "
            << (g_total - g_failed) << "/" << g_total << " checks passed\n";

  if (g_root.wstring().find(L"endfield-input-stats") != std::wstring::npos) {
    std::error_code cleanup_error;
    fs::remove_all(g_root, cleanup_error);
  }
  return g_failed == 0 ? 0 : 1;
}