#pragma once
#ifndef ENDFIELD_INPUT_STATS_H
#define ENDFIELD_INPUT_STATS_H

// Privacy-preserving, aggregate input statistics for EndfieldIME.
//
// The core accepts numeric counts, a caller-supplied monotonic tick and a local
// day label. It never accepts committed text, preedit, key names, clipboard
// data, application names or window titles. The persistent file contains only
// versioned aggregate counts and durations; it has no per-keystroke timestamps
// and no free-form fields other than the YYYY-MM-DD label.
//
// This header is deliberately header-only and registry-free. Callers supply an
// explicit user data directory (normally the EndfieldIME profile directory), so
// settings UI, the IME and tests can share the same contract without linking a
// service singleton. Only the Win32 file API and std::mutex are used.
//
// ---------------------------------------------------------------------------
// Metric definitions
// ---------------------------------------------------------------------------
// candidate_characters / direct_characters
//   candidate_characters is the sum supplied to RecordCommit: visible
//   characters confirmed from an IME candidate. direct_characters is the sum
//   supplied to RecordDirect: characters that reached the document without a
//   candidate confirmation (punctuation, Latin text, digits, raw-return
//   echoes). This core receives numbers only and never inspects text. Version 1
//   files store one committed column and read as candidate_characters.
//
// processed_keydowns
//   Number of RecordKey calls. Each call represents one logical keydown that
//   the server accepted/handled for Rime, plus Backspace/Delete passed through
//   to the application. Other rejected keys are excluded. The caller also decides
//   whether OS auto-repeat keydowns are logical events; this core records one
//   event per call.
//
// delete_keydowns
//   Subset of processed_keydowns for which deletion was true. This is intended
//   for Backspace and Delete keydowns, not for a deletion inferred from text.
//
// delete_key_ratio
//   delete_keydowns / processed_keydowns (0 when the denominator is 0). Both
//   the numerator and denominator are stored, so the definition is auditable.
//
// active_milliseconds
//   Sum of intervals between consecutive recorded events whose length is in
//   (0, 5000] ms. Gaps longer than kInputStatsIdleCutoffMs are treated as idle
//   and add nothing. The first event in a new store contributes no interval. An
//   interval is attributed to the local day supplied with its later event, so a
//   short interval crossing midnight belongs to the new day. Intervals are
//   observed in memory; a process restart starts with an empty previous-event
//   slot. Ticks are expected to be monotonic; a backward tick contributes no
//   interval and does not move the watermark backwards. If several processes
//   record independently, their observed intervals are additive after a merge.
//
// average_characters_per_minute
//   input characters (candidate + direct) per minute of active_milliseconds
//   (0 when active_milliseconds is 0). This is the average typing speed over
//   time that was actually active, not over wall-clock time including idle
//   pauses.
//
// candidate_ratio
//   candidate_characters / (candidate + direct). Shows how much of the typed
//   output came from confirmed candidates rather than direct output.
//
// keys_per_character
//   processed_keydowns / (candidate + direct). Average key cost per character;
//   a scheme-independent efficiency signal.
//
// peak_characters_per_minute ("fastest")
//   The largest number of committed characters observed in any fixed rolling
//   60-second wall-clock window. One committed character in a window therefore
//   yields 1 cpm, never an instantaneous spike such as 6000 cpm. The peak is
//   tracked live and persisted as a maximum, and merges take the maximum across
//   writers. It is a lower bound of the global peak: two processes whose 60 s
//   windows do not overlap can each persist their own local peak. A window that
//   crosses midnight is attributed to the day of the commit that reaches it.
//
// ---------------------------------------------------------------------------
// Recording, retries and persistence
// ---------------------------------------------------------------------------
// RecordKey/RecordCommit only update memory. Call Flush periodically (for
// example on the server's timer and during orderly shutdown) to persist
// unflushed deltas. The server owns that durable flush cadence; this core never
// starts a background thread or timer. Flush holds an exclusive lock file,
// reads the current aggregate file, merges a snapshot of the pending deltas,
// writes a same-directory temporary file, flushes it, and atomically replaces
// the aggregate. Disk I/O never holds the state mutex used by the recording
// path. A failed Flush keeps the pending deltas, so calling Flush again does
// not double count a completed merge. If the file is malformed or written by a
// newer format version, the store becomes read-only: it reports an error and
// never replaces the file. The file is preserved for diagnosis or a future
// build. A successful Load (or a later Flush after the file is repaired)
// clears read-only mode.
//
// Abrupt process exit can lose at most the deltas recorded since the last
// successful Flush.
//
// Every record call has an optional trailing event_id (default 0). A non-zero
// event_id is the only retry key: a store keeps a small in-memory ring of
// recent non-zero ids and ignores a repeated id, so callers that retry must
// reuse the same non-zero event_id. event_id == 0 means no deduplication at all;
// two legitimate events with the same tick, kind, count and day must both be
// recorded. Callers therefore choose either unique non-zero ids for replay
// safety or 0 for fire-and-forget recording. The ring is not persisted: a retry
// after a process restart cannot be recognised, and ids only need to be unique
// within one store/process.
//
// The aggregate file is bounded to kInputStatsRetainedDays day rows and
// kInputStatsMaxFileBytes. When the bound is exceeded, the oldest day rows are
// dropped while the lifetime row keeps the full totals. Moving the user data
// directory moves the aggregate file with it; construct a store with the new
// explicit directory to keep the data.
//
// Thread safety: RecordKey/RecordCommit, summaries, Load and Flush may be called
// concurrently. Recording takes a short state mutex only. Flush and Load share a
// separate serialization mutex; Flush also takes the cross-process lock file.
// Flush hands the pending aggregate to its in-flight slot under the state mutex,
// performs disk I/O with the state mutex released, and finalizes or rolls back
// under the state mutex. Load reads the atomically replaced file and only takes
// the state mutex to swap in the refreshed base. The key path therefore never
// waits for a disk read, fsync or replace.
//
// ---------------------------------------------------------------------------
// File format (version 2, ASCII TSV; version 1 is still read)
// ---------------------------------------------------------------------------
//   # EndfieldIME aggregate input statistics (counts and durations only)
//   version<TAB>2
//   lifetime<TAB><candidate><TAB><direct><TAB><keys><TAB><deletes><TAB>
//            <active_ms><TAB><peak_cpm>
//   day<TAB>YYYY-MM-DD<TAB><candidate><TAB><direct><TAB><keys><TAB><deletes>
//       <TAB><active_ms><TAB><peak_cpm>
//
// Version 1 rows have one <chars> column where version 2 has <candidate> and
// <direct>; version 1 values read as candidate characters. Lines beginning with
// '#' are comments. Numeric fields are unsigned decimal.
// The file has exactly one lifetime row; day rows are unique. Duplicate rows,
// invalid day labels, deletes > keys, unknown row kinds, overlong lines, an
// over-sized file, a missing lifetime row and an empty file are malformed.

#include <windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace weasel {
namespace endfield {

// Current on-disk format. Version 2 splits committed characters into
// candidate-confirmed characters and direct output (punctuation, Latin text,
// numbers and raw-return echoes). Version 1 files are still read and are
// upgraded on the next flush. A file with a larger version is treated as newer
// and is never overwritten by this build.
inline constexpr std::uint32_t kInputStatsFormatVersion = 2;
inline constexpr std::uint32_t kInputStatsMinReadableVersion = 1;
// An inter-event gap longer than this is idle time and is not active typing.
inline constexpr std::uint64_t kInputStatsIdleCutoffMs = 5000;
// Fixed rolling peak-speed window.
inline constexpr std::uint64_t kInputStatsPeakWindowMs = 60000;
// Bound on retained day rows. Lifetime totals are retained independently.
inline constexpr std::size_t kInputStatsRetainedDays = 4096;
// Bound on accepted aggregate-file size.
inline constexpr std::size_t kInputStatsMaxFileBytes = 4u * 1024u * 1024u;
// File name below the explicit user data directory.
inline constexpr wchar_t kInputStatsFileName[] = L"endfield.input-stats.tsv";

// One day row or the lifetime row. All fields are raw aggregates; metric
// functions below derive ratios and rates. day is empty for lifetime summaries.
struct InputStatsSummary {
  std::string day;
  // Characters confirmed from an IME candidate.
  std::uint64_t candidate_characters = 0;
  // Characters that reached the document without a candidate confirmation:
  // punctuation, Latin text, digits and raw-return echoes.
  std::uint64_t direct_characters = 0;
  std::uint64_t processed_keydowns = 0;
  std::uint64_t delete_keydowns = 0;
  std::uint64_t active_milliseconds = 0;
  std::uint64_t peak_characters_per_minute = 0;
};

// Main volume metric: every character that entered the document, however it was
// committed. Rate and per-character metrics use this denominator so direct
// output is no longer invisible to the averages.
inline std::uint64_t InputStatsInputCharacters(
    const InputStatsSummary& summary) noexcept {
  return summary.candidate_characters + summary.direct_characters;
}

// Snapshot of the lifetime row plus every retained day row, ascending by day.
// The lifetime row includes days that were pruned from the bounded daily set.
struct InputStatsSnapshot {
  std::vector<InputStatsSummary> days;
  InputStatsSummary lifetime;
};

// True for a real YYYY-MM-DD calendar day (Gregorian leap-year rules).
inline bool InputStatsIsValidDay(std::string_view day) noexcept {
  if (day.size() != 10 || day[4] != '-' || day[7] != '-')
    return false;
  int values[3] = {0, 0, 0};
  int index = 0;
  for (std::size_t position = 0; position < day.size();) {
    if (day[position] == '-') {
      ++position;
      continue;
    }
    if (index >= 3 || day[position] < '0' || day[position] > '9')
      return false;
    int value = 0;
    std::size_t digits = 0;
    while (position < day.size() && day[position] >= '0' &&
           day[position] <= '9') {
      value = value * 10 + (day[position] - '0');
      ++digits;
      ++position;
    }
    if (digits != (index == 0 ? 4 : 2))
      return false;
    values[index++] = value;
  }
  if (index != 3)
    return false;
  const int year = values[0];
  const int month = values[1];
  const int day_of_month = values[2];
  if (year < 1 || month < 1 || month > 12 || day_of_month < 1)
    return false;
  static constexpr int kDaysInMonth[12] = {31, 28, 31, 30, 31, 30,
                                           31, 31, 30, 31, 30, 31};
  int limit = kDaysInMonth[month - 1];
  if (month == 2) {
    const bool leap =
        (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    if (leap)
      limit = 29;
  }
  return day_of_month <= limit;
}

// Input characters per minute of active typing time. 0 when inactive.
inline double InputStatsAverageCharsPerMinute(
    const InputStatsSummary& summary) noexcept {
  if (summary.active_milliseconds == 0)
    return 0.0;
  return static_cast<double>(InputStatsInputCharacters(summary)) * 60000.0 /
         static_cast<double>(summary.active_milliseconds);
}

// Candidate-confirmed share of all input characters. 0 when nothing was typed.
inline double InputStatsCandidateRatio(
    const InputStatsSummary& summary) noexcept {
  const std::uint64_t total = InputStatsInputCharacters(summary);
  if (total == 0)
    return 0.0;
  return static_cast<double>(summary.candidate_characters) /
         static_cast<double>(total);
}

// Processed keydowns per input character: how much typing one character cost.
// 0 when nothing was typed.
inline double InputStatsKeysPerCharacter(
    const InputStatsSummary& summary) noexcept {
  const std::uint64_t total = InputStatsInputCharacters(summary);
  if (total == 0)
    return 0.0;
  return static_cast<double>(summary.processed_keydowns) /
         static_cast<double>(total);
}

// delete_keydowns / processed_keydowns. 0 when no keydown was processed.
inline double InputStatsDeleteKeyRatio(
    const InputStatsSummary& summary) noexcept {
  if (summary.processed_keydowns == 0)
    return 0.0;
  return static_cast<double>(summary.delete_keydowns) /
         static_cast<double>(summary.processed_keydowns);
}

namespace input_stats_detail {

inline constexpr std::size_t kPeakBuckets =
    static_cast<std::size_t>(kInputStatsPeakWindowMs / 1000);
inline constexpr std::size_t kMaxLineBytes = 256;
inline constexpr std::size_t kReplayRingSize = 64;

static_assert(kInputStatsPeakWindowMs % 1000 == 0,
              "peak window must be a whole number of seconds");
static_assert(kPeakBuckets > 0, "peak window must contain at least one second");

struct Totals {
  std::uint64_t candidate_characters = 0;
  std::uint64_t direct_characters = 0;
  std::uint64_t processed_keydowns = 0;
  std::uint64_t delete_keydowns = 0;
  std::uint64_t active_milliseconds = 0;
  std::uint64_t peak_characters_per_minute = 0;
};

inline std::uint64_t SaturatingAdd(std::uint64_t left,
                                   std::uint64_t right) noexcept {
  const std::uint64_t maximum = (std::numeric_limits<std::uint64_t>::max)();
  return right > maximum - left ? maximum : left + right;
}

inline void AddTotals(Totals* destination, const Totals& source) noexcept {
  destination->candidate_characters = SaturatingAdd(
      destination->candidate_characters, source.candidate_characters);
  destination->direct_characters =
      SaturatingAdd(destination->direct_characters, source.direct_characters);
  destination->processed_keydowns =
      SaturatingAdd(destination->processed_keydowns,
                    source.processed_keydowns);
  destination->delete_keydowns =
      SaturatingAdd(destination->delete_keydowns, source.delete_keydowns);
  destination->active_milliseconds =
      SaturatingAdd(destination->active_milliseconds,
                    source.active_milliseconds);
  if (source.peak_characters_per_minute >
      destination->peak_characters_per_minute)
    destination->peak_characters_per_minute =
        source.peak_characters_per_minute;
}

inline Totals Combined(const Totals& left, const Totals& right) noexcept {
  Totals result = left;
  AddTotals(&result, right);
  return result;
}

inline bool IsZero(const Totals& totals) noexcept {
  return totals.candidate_characters == 0 && totals.direct_characters == 0 &&
         totals.processed_keydowns == 0 && totals.delete_keydowns == 0 &&
         totals.active_milliseconds == 0 &&
         totals.peak_characters_per_minute == 0;
}

struct StatsData {
  Totals lifetime;
  std::map<std::string, Totals, std::less<>> days;
};

inline bool IsEmpty(const StatsData& data) noexcept {
  return IsZero(data.lifetime) && data.days.empty();
}

inline void MergeStats(StatsData* destination, const StatsData& source) {
  AddTotals(&destination->lifetime, source.lifetime);
  for (const auto& entry : source.days)
    AddTotals(&destination->days[entry.first], entry.second);
}

inline InputStatsSummary MakeSummary(std::string day,
                                     const Totals& totals) {
  InputStatsSummary summary;
  summary.day = std::move(day);
  summary.candidate_characters = totals.candidate_characters;
  summary.direct_characters = totals.direct_characters;
  summary.processed_keydowns = totals.processed_keydowns;
  summary.delete_keydowns = totals.delete_keydowns;
  summary.active_milliseconds = totals.active_milliseconds;
  summary.peak_characters_per_minute = totals.peak_characters_per_minute;
  return summary;
}

inline bool ParseUInt64(std::string_view text,
                        std::uint64_t* value) noexcept {
  if (text.empty() || text.size() > 20)
    return false;
  const std::uint64_t maximum = (std::numeric_limits<std::uint64_t>::max)();
  std::uint64_t result = 0;
  for (const char character : text) {
    if (character < '0' || character > '9')
      return false;
    const std::uint64_t digit =
        static_cast<std::uint64_t>(character - '0');
    if (result > (maximum - digit) / 10)
      return false;
    result = result * 10 + digit;
  }
  *value = result;
  return true;
}

inline bool SplitTabs(std::string_view line,
                      std::array<std::string_view, 8>* fields,
                      std::size_t* field_count) noexcept {
  *field_count = 0;
  std::size_t start = 0;
  for (;;) {
    if (*field_count >= fields->size())
      return false;
    const std::size_t tab = line.find('\t', start);
    (*fields)[(*field_count)++] =
        line.substr(start, tab == std::string_view::npos
                               ? std::string_view::npos
                               : tab - start);
    if (tab == std::string_view::npos)
      return true;
    start = tab + 1;
  }
}

enum class ReadStatus {
  kOk,
  kMissing,
  kIoeError,
  kMalformed,
  kNewer,
};

inline ReadStatus Malformed(std::string* error, std::size_t line) {
  if (error)
    *error = "input statistics file is malformed (line " +
             std::to_string(line) + ")";
  return ReadStatus::kMalformed;
}

inline ReadStatus ParseStatsFile(std::string_view bytes, StatsData* data,
                                 std::string* error) {
  *data = StatsData{};
  if (bytes.size() >= 3 &&
      static_cast<unsigned char>(bytes[0]) == 0xEF &&
      static_cast<unsigned char>(bytes[1]) == 0xBB &&
      static_cast<unsigned char>(bytes[2]) == 0xBF)
    bytes.remove_prefix(3);
  if (bytes.empty())
    return Malformed(error, 1);

  bool saw_version = false;
  bool saw_lifetime = false;
  std::uint32_t format_version = 0;
  std::size_t line_number = 0;
  while (!bytes.empty()) {
    const std::size_t newline = bytes.find('\n');
    std::string_view line =
        newline == std::string_view::npos ? bytes : bytes.substr(0, newline);
    bytes = newline == std::string_view::npos
                ? std::string_view{}
                : bytes.substr(newline + 1);
    ++line_number;
    if (!line.empty() && line.back() == '\r')
      line.remove_suffix(1);
    if (line.empty() || line.front() == '#')
      continue;
    if (line.size() > kMaxLineBytes)
      return Malformed(error, line_number);

    std::array<std::string_view, 8> fields{};
    std::size_t field_count = 0;
    if (!SplitTabs(line, &fields, &field_count))
      return Malformed(error, line_number);

    if (!saw_version) {
      std::uint64_t version = 0;
      if (field_count != 2 || fields[0] != "version" ||
          !ParseUInt64(fields[1], &version) || version == 0)
        return Malformed(error, line_number);
      if (version > kInputStatsFormatVersion) {
        if (error)
          *error =
              "input statistics file uses a newer format version (" +
              std::to_string(version) + " > " +
              std::to_string(kInputStatsFormatVersion) + ")";
        return ReadStatus::kNewer;
      }
      if (version < kInputStatsMinReadableVersion)
        return Malformed(error, line_number);
      format_version = static_cast<std::uint32_t>(version);
      saw_version = true;
      continue;
    }

    if (fields[0] == "version")
      return Malformed(error, line_number);

    if (fields[0] == "lifetime") {
      // Version 1 stores committed characters only; version 2 adds the direct
      // output column right after the candidate column.
      const bool split = format_version >= 2;
      if (field_count != (split ? 7u : 6u) || saw_lifetime)
        return Malformed(error, line_number);
      Totals totals;
      const std::size_t key_index = split ? 3 : 2;
      if (!ParseUInt64(fields[1], &totals.candidate_characters) ||
          (split && !ParseUInt64(fields[2], &totals.direct_characters)) ||
          !ParseUInt64(fields[key_index], &totals.processed_keydowns) ||
          !ParseUInt64(fields[key_index + 1], &totals.delete_keydowns) ||
          !ParseUInt64(fields[key_index + 2], &totals.active_milliseconds) ||
          !ParseUInt64(fields[key_index + 3],
                       &totals.peak_characters_per_minute) ||
          totals.delete_keydowns > totals.processed_keydowns)
        return Malformed(error, line_number);
      data->lifetime = totals;
      saw_lifetime = true;
      continue;
    }

    if (fields[0] == "day") {
      const bool split = format_version >= 2;
      if (field_count != (split ? 8u : 7u) || !InputStatsIsValidDay(fields[1]))
        return Malformed(error, line_number);
      if (data->days.size() >= kInputStatsRetainedDays)
        return Malformed(error, line_number);
      Totals totals;
      const std::size_t key_index = split ? 4 : 3;
      if (!ParseUInt64(fields[2], &totals.candidate_characters) ||
          (split && !ParseUInt64(fields[3], &totals.direct_characters)) ||
          !ParseUInt64(fields[key_index], &totals.processed_keydowns) ||
          !ParseUInt64(fields[key_index + 1], &totals.delete_keydowns) ||
          !ParseUInt64(fields[key_index + 2], &totals.active_milliseconds) ||
          !ParseUInt64(fields[key_index + 3],
                       &totals.peak_characters_per_minute) ||
          totals.delete_keydowns > totals.processed_keydowns)
        return Malformed(error, line_number);
      if (data->days.find(fields[1]) != data->days.end())
        return Malformed(error, line_number);
      data->days.emplace(std::string(fields[1]), totals);
      continue;
    }

    return Malformed(error, line_number);
  }

  if (!saw_version || !saw_lifetime)
    return Malformed(error, line_number);
  return ReadStatus::kOk;
}

inline std::string Win32Error(const char* action, DWORD code) {
  return std::string(action) + " (Win32 error " + std::to_string(code) + ")";
}

inline bool ValidateStatsDirectory(const std::filesystem::path& directory,
                                    std::string* error) {
  if (directory.empty()) {
    if (error)
      *error = "input statistics directory is empty";
    return false;
  }
  if (!directory.is_absolute()) {
    if (error)
      *error = "input statistics directory must be an absolute path";
    return false;
  }
  const DWORD attributes = GetFileAttributesW(directory.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    if (error)
      *error = "input statistics directory does not exist (" +
               std::to_string(GetLastError()) + ")";
    return false;
  }
  if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    if (error)
      *error = "input statistics path is not a directory";
    return false;
  }
  return true;
}

inline ReadStatus ReadStatsFile(const std::filesystem::path& path,
                                StatsData* data, std::string* error) {
  *data = StatsData{};
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE |
                                FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                            nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    const DWORD code = GetLastError();
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
      return ReadStatus::kMissing;
    if (error)
      *error = Win32Error("cannot open input statistics file", code);
    return ReadStatus::kIoeError;
  }

  LARGE_INTEGER size{};
  if (!GetFileSizeEx(file, &size)) {
    const DWORD code = GetLastError();
    CloseHandle(file);
    if (error)
      *error = Win32Error("cannot size input statistics file", code);
    return ReadStatus::kIoeError;
  }
  if (size.QuadPart < 0 ||
      static_cast<std::uint64_t>(size.QuadPart) > kInputStatsMaxFileBytes) {
    CloseHandle(file);
    if (error)
      *error = "input statistics file is larger than the supported bound";
    return ReadStatus::kMalformed;
  }

  std::string bytes;
  bytes.resize(static_cast<std::size_t>(size.QuadPart));
  std::size_t offset = 0;
  while (offset < bytes.size()) {
    const std::size_t remaining = bytes.size() - offset;
    const DWORD chunk = static_cast<DWORD>(
        remaining > 1024u * 1024u ? 1024u * 1024u : remaining);
    DWORD read = 0;
    if (!ReadFile(file, bytes.data() + offset, chunk, &read, nullptr)) {
      const DWORD code = GetLastError();
      CloseHandle(file);
      if (error)
        *error = Win32Error("cannot read input statistics file", code);
      return ReadStatus::kIoeError;
    }
    if (read == 0)
      break;
    offset += read;
  }
  CloseHandle(file);
  if (offset != bytes.size()) {
    if (error)
      *error = "input statistics file ended unexpectedly";
    return ReadStatus::kIoeError;
  }
  return ParseStatsFile(bytes, data, error);
}

inline std::string SerializeStats(const StatsData& data) {
  std::string output;
  output.reserve(160 + data.days.size() * 88);
  output +=
      "# EndfieldIME aggregate input statistics (counts and durations only)\n";
  output += "version\t";
  output += std::to_string(kInputStatsFormatVersion);
  output += "\n";
  output += "lifetime";
  output += '\t';
  output += std::to_string(data.lifetime.candidate_characters);
  output += '\t';
  output += std::to_string(data.lifetime.direct_characters);
  output += '\t';
  output += std::to_string(data.lifetime.processed_keydowns);
  output += '\t';
  output += std::to_string(data.lifetime.delete_keydowns);
  output += '\t';
  output += std::to_string(data.lifetime.active_milliseconds);
  output += '\t';
  output += std::to_string(data.lifetime.peak_characters_per_minute);
  output += '\n';
  for (const auto& entry : data.days) {
    output += "day\t";
    output += entry.first;
    output += '\t';
    output += std::to_string(entry.second.candidate_characters);
    output += '\t';
    output += std::to_string(entry.second.direct_characters);
    output += '\t';
    output += std::to_string(entry.second.processed_keydowns);
    output += '\t';
    output += std::to_string(entry.second.delete_keydowns);
    output += '\t';
    output += std::to_string(entry.second.active_milliseconds);
    output += '\t';
    output += std::to_string(entry.second.peak_characters_per_minute);
    output += '\n';
  }
  return output;
}

inline void PruneDays(StatsData* data) {
  while (data->days.size() > kInputStatsRetainedDays)
    data->days.erase(data->days.begin());
}

class ScopedFileLock {
 public:
  ScopedFileLock() = default;
  ~ScopedFileLock() { Release(); }
  ScopedFileLock(const ScopedFileLock&) = delete;
  ScopedFileLock& operator=(const ScopedFileLock&) = delete;

  bool Acquire(const std::filesystem::path& path, std::string* error) {
    constexpr int kAttempts = 400;
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
      HANDLE handle =
          CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (handle != INVALID_HANDLE_VALUE) {
        handle_ = handle;
        return true;
      }
      const DWORD code = GetLastError();
      if ((code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION) &&
          attempt + 1 < kAttempts) {
        Sleep(5);
        continue;
      }
      if (error)
        *error = Win32Error("cannot lock input statistics file", code);
      return false;
    }
    if (error)
      *error = "timed out waiting for the input statistics lock";
    return false;
  }

 private:
  void Release() {
    if (handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
      handle_ = INVALID_HANDLE_VALUE;
    }
  }

  HANDLE handle_ = INVALID_HANDLE_VALUE;
};

inline std::filesystem::path LockPathFor(
    const std::filesystem::path& stats_file) {
  return std::filesystem::path(stats_file.native() + L".lock");
}

inline bool WriteAll(HANDLE file, std::string_view bytes) {
  std::size_t offset = 0;
  while (offset < bytes.size()) {
    const std::size_t remaining = bytes.size() - offset;
    const DWORD chunk = static_cast<DWORD>(
        remaining > 1024u * 1024u ? 1024u * 1024u : remaining);
    DWORD written = 0;
    if (!WriteFile(file, bytes.data() + offset, chunk, &written, nullptr))
      return false;
    if (written == 0)
      return false;
    offset += written;
  }
  return true;
}

inline bool WriteStatsFileAtomically(const std::filesystem::path& target,
                                     std::string_view bytes,
                                     std::string* error) {
  const DWORD process = GetCurrentProcessId();
  const ULONGLONG tick = GetTickCount64();
  for (int attempt = 0; attempt < 16; ++attempt) {
    std::wstring suffix = L".tmp-" + std::to_wstring(process) + L"-" +
                          std::to_wstring(tick) + L"-" +
                          std::to_wstring(attempt);
    const std::filesystem::path temporary(target.native() + suffix);
    HANDLE file =
        CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      const DWORD code = GetLastError();
      if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS)
        continue;
      if (error)
        *error = Win32Error("cannot create a temporary statistics file", code);
      return false;
    }

    bool okay = WriteAll(file, bytes);
    DWORD write_error = okay ? ERROR_SUCCESS : GetLastError();
    if (okay && !FlushFileBuffers(file)) {
      okay = false;
      write_error = GetLastError();
    }
    CloseHandle(file);
    if (!okay) {
      DeleteFileW(temporary.c_str());
      if (error)
        *error = Win32Error("cannot write a temporary statistics file",
                            write_error);
      return false;
    }

    const DWORD target_attributes = GetFileAttributesW(target.c_str());
    bool replaced = false;
    DWORD replace_error = ERROR_SUCCESS;
    if (target_attributes != INVALID_FILE_ATTRIBUTES) {
      if (ReplaceFileW(target.c_str(), temporary.c_str(), nullptr,
                       REPLACEFILE_WRITE_THROUGH, nullptr, nullptr)) {
        replaced = true;
      } else {
        replace_error = GetLastError();
        if (MoveFileExW(temporary.c_str(), target.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
          replaced = true;
      }
    } else {
      const DWORD attribute_error = GetLastError();
      if (attribute_error != ERROR_FILE_NOT_FOUND &&
          attribute_error != ERROR_PATH_NOT_FOUND) {
        if (error)
          *error = Win32Error("cannot inspect the statistics file",
                              attribute_error);
        DeleteFileW(temporary.c_str());
        return false;
      }
      if (MoveFileExW(temporary.c_str(), target.c_str(),
                      MOVEFILE_WRITE_THROUGH))
        replaced = true;
      else
        replace_error = GetLastError();
    }
    if (!replaced) {
      DeleteFileW(temporary.c_str());
      if (error)
        *error = Win32Error("cannot replace the statistics file",
                            replace_error);
      return false;
    }
    return true;
  }
  if (error)
    *error = "cannot allocate a unique temporary statistics file";
  return false;
}

}  // namespace input_stats_detail

// Thread-safe owner of an aggregate statistics file below an explicit user
// data directory. Construction performs one read-only Load; no file or lock is
// created until the first Flush. The store is non-copyable and non-movable.
class InputStatsStore {
 public:
  explicit InputStatsStore(std::filesystem::path user_data_directory);
  ~InputStatsStore() = default;

  InputStatsStore(const InputStatsStore&) = delete;
  InputStatsStore& operator=(const InputStatsStore&) = delete;
  InputStatsStore(InputStatsStore&&) = delete;
  InputStatsStore& operator=(InputStatsStore&&) = delete;

  // Re-reads the aggregate file. Unflushed deltas are preserved. Returns false
  // on a missing directory, I/O failure, malformed file or newer version. A
  // malformed/newer file sets read_only(); it is never truncated or replaced.
  bool Load(std::string* error = nullptr);

  // Locks, re-reads, merges pending deltas and atomically replaces the file.
  // On failure the pending deltas are kept, so Flush can be retried safely.
  bool Flush(std::string* error = nullptr);

  // Records one processed keydown. The server must call this only for keydowns
  // Rime accepted/handled or a Backspace/Delete passed through. deletion marks
  // Backspace/Delete. The day is a local YYYY-MM-DD label. event_id is optional
  // (0 = never dedupe); retries must reuse the same non-zero event_id.
  bool RecordKey(bool deletion, std::uint64_t tick_ms,
                 std::string_view local_day, std::uint64_t event_id = 0);

  // Records one confirmed candidate batch containing character_count visible characters.
  // character_count == 0 is a no-op. event_id is optional (0 = never dedupe);
  // see RecordKey.
  bool RecordCommit(std::uint64_t character_count, std::uint64_t tick_ms,
                    std::string_view local_day, std::uint64_t event_id = 0);

  // Records direct output that reached the document without a candidate
  // confirmation: punctuation, Latin text, digits or a raw-return echo.
  // character_count == 0 is a no-op; event_id follows RecordKey.
  bool RecordDirect(std::uint64_t character_count, std::uint64_t tick_ms,
                    std::string_view local_day, std::uint64_t event_id = 0);

  // A valid day with no recorded activity returns a zeroed summary carrying
  // that day. An invalid label returns a default (empty-day) summary.
  InputStatsSummary SummaryForDay(std::string_view local_day) const;
  InputStatsSummary LifetimeSummary() const;
  InputStatsSnapshot Snapshot() const;
  std::vector<InputStatsSummary> DailySummaries() const;

  bool read_only() const;
  std::string last_error() const;
  std::filesystem::path path() const;

  static std::filesystem::path FilePathForDirectory(
      const std::filesystem::path& user_data_directory) {
    if (user_data_directory.empty())
      return {};
    return user_data_directory / kInputStatsFileName;
  }

 private:
  // Reads and validates the aggregate without touching mutable state. Used by
  // construction and Load so disk I/O never blocks the recording mutex.
  bool ReadAggregate(input_stats_detail::StatsData* data, bool* read_only,
                     std::string* error) const;
  bool RecordEvent(bool commit, bool deletion, bool candidate,
                   std::uint64_t character_count, std::uint64_t tick_ms,
                   std::string_view local_day, std::uint64_t event_id);
  void UpdateActiveTime(std::uint64_t tick_ms, const std::string& local_day);
  void UpdatePeakWindow(std::uint64_t tick_ms,
                        std::uint64_t character_count);
  bool IsReplay(std::uint64_t event_id) const;
  void RememberEvent(std::uint64_t event_id);

  std::filesystem::path directory_;
  std::filesystem::path file_;

  // State mutex: short critical sections only (counters, summary copy, swap of
  // pending deltas). Never held across file I/O or fsync.
  mutable std::mutex mutex_;
  // Serializes Load and Flush (and their disk work) without blocking recorders.
  mutable std::mutex flush_mutex_;

  input_stats_detail::StatsData base_;
  input_stats_detail::StatsData pending_;
  // Deltas currently owned by an in-progress Flush. Summaries include them so
  // a concurrent snapshot does not briefly lose counts.
  input_stats_detail::StatsData flushing_;
  bool loaded_ = false;
  bool read_only_ = false;
  std::string last_error_;

  bool has_last_event_ = false;
  std::uint64_t last_event_tick_ = 0;

  std::array<std::uint64_t, input_stats_detail::kPeakBuckets> peak_buckets_{};
  bool has_peak_bucket_ = false;
  std::uint64_t peak_last_bucket_ = 0;
  std::uint64_t peak_window_characters_ = 0;

  std::array<std::uint64_t, input_stats_detail::kReplayRingSize> replay_ids_{};
  std::size_t replay_next_ = 0;
  std::size_t replay_count_ = 0;
};

inline InputStatsStore::InputStatsStore(
    std::filesystem::path user_data_directory)
    : directory_(std::move(user_data_directory)),
      file_(FilePathForDirectory(directory_)) {
  input_stats_detail::StatsData loaded;
  bool read_only = false;
  std::string error;
  if (ReadAggregate(&loaded, &read_only, &error)) {
    base_ = std::move(loaded);
    loaded_ = true;
  } else {
    loaded_ = false;
    read_only_ = read_only;
    last_error_ = std::move(error);
  }
}

inline bool InputStatsStore::ReadAggregate(
    input_stats_detail::StatsData* data, bool* read_only,
    std::string* error) const {
  *data = input_stats_detail::StatsData{};
  *read_only = false;
  if (error)
    error->clear();
  if (!input_stats_detail::ValidateStatsDirectory(directory_, error))
    return false;

  std::string read_error;
  switch (input_stats_detail::ReadStatsFile(file_, data, &read_error)) {
    case input_stats_detail::ReadStatus::kOk:
      return true;
    case input_stats_detail::ReadStatus::kMissing:
      *data = input_stats_detail::StatsData{};
      return true;
    case input_stats_detail::ReadStatus::kMalformed:
    case input_stats_detail::ReadStatus::kNewer:
      *read_only = true;
      if (error)
        *error = std::move(read_error);
      return false;
    case input_stats_detail::ReadStatus::kIoeError:
      if (error)
        *error = std::move(read_error);
      return false;
  }
  if (error)
    *error = "unexpected input statistics read status";
  return false;
}

inline bool InputStatsStore::Load(std::string* error) {
  std::lock_guard<std::mutex> flush_lock(flush_mutex_);
  input_stats_detail::StatsData loaded;
  bool read_only = false;
  std::string local_error;
  const bool loaded_ok = ReadAggregate(&loaded, &read_only, &local_error);

  std::lock_guard<std::mutex> state_lock(mutex_);
  if (loaded_ok) {
    base_ = std::move(loaded);
    loaded_ = true;
    read_only_ = false;
    last_error_.clear();
  } else {
    loaded_ = false;
    if (read_only)
      read_only_ = true;
    last_error_ = local_error;
  }
  if (error)
    *error = loaded_ok ? std::string() : local_error;
  return loaded_ok;
}

inline bool InputStatsStore::Flush(std::string* error) {
  // Serializes disk work and Load, but deliberately does not hold the state
  // mutex during the file read, temporary write, fsync or atomic replace.
  std::lock_guard<std::mutex> flush_lock(flush_mutex_);
  if (error)
    error->clear();

  std::string local_error;
  if (!input_stats_detail::ValidateStatsDirectory(directory_, &local_error)) {
    std::lock_guard<std::mutex> state_lock(mutex_);
    loaded_ = false;
    last_error_ = local_error;
    if (error)
      *error = std::move(local_error);
    return false;
  }

  input_stats_detail::ScopedFileLock file_lock;
  if (!file_lock.Acquire(input_stats_detail::LockPathFor(file_),
                         &local_error)) {
    std::lock_guard<std::mutex> state_lock(mutex_);
    last_error_ = local_error;
    if (error)
      *error = std::move(local_error);
    return false;
  }

  input_stats_detail::StatsData disk;
  std::string read_error;
  const input_stats_detail::ReadStatus status =
      input_stats_detail::ReadStatsFile(file_, &disk, &read_error);
  if (status == input_stats_detail::ReadStatus::kMalformed ||
      status == input_stats_detail::ReadStatus::kNewer ||
      status == input_stats_detail::ReadStatus::kIoeError) {
    std::lock_guard<std::mutex> state_lock(mutex_);
    if (status != input_stats_detail::ReadStatus::kIoeError)
      read_only_ = true;
    loaded_ = false;
    last_error_ = read_error;
    if (error)
      *error = std::move(read_error);
    return false;
  }

  // O(1) hand-off: recorders keep appending to pending_ while this flush owns
  // flushing_; summaries combine base_ + flushing_ + pending_.
  {
    std::lock_guard<std::mutex> state_lock(mutex_);
    flushing_ = std::move(pending_);
    pending_ = input_stats_detail::StatsData{};
  }

  input_stats_detail::StatsData merged = disk;
  input_stats_detail::MergeStats(&merged, flushing_);
  input_stats_detail::PruneDays(&merged);

  if (!input_stats_detail::IsEmpty(flushing_)) {
    std::string write_error;
    const bool wrote = input_stats_detail::WriteStatsFileAtomically(
        file_, input_stats_detail::SerializeStats(merged), &write_error);
    std::lock_guard<std::mutex> state_lock(mutex_);
    if (!wrote) {
      // Put the unsaved snapshot back in front of any events that arrived
      // during I/O. A retried Flush merges it once.
      input_stats_detail::MergeStats(&pending_, flushing_);
      flushing_ = input_stats_detail::StatsData{};
      base_ = std::move(disk);
      loaded_ = true;
      read_only_ = false;
      last_error_ = write_error;
      if (error)
        *error = std::move(write_error);
      return false;
    }
    base_ = std::move(merged);
    flushing_ = input_stats_detail::StatsData{};
    loaded_ = true;
    read_only_ = false;
    last_error_.clear();
    return true;
  }

  {
    // Nothing needed to be written; still refresh from the validated file.
    std::lock_guard<std::mutex> state_lock(mutex_);
    base_ = std::move(disk);
    flushing_ = input_stats_detail::StatsData{};
    loaded_ = true;
    read_only_ = false;
    last_error_.clear();
  }
  return true;
}

inline bool InputStatsStore::RecordKey(bool deletion, std::uint64_t tick_ms,
                                       std::string_view local_day,
                                       std::uint64_t event_id) {
  return RecordEvent(false, deletion, false, 0, tick_ms, local_day, event_id);
}

inline bool InputStatsStore::RecordCommit(std::uint64_t character_count,
                                          std::uint64_t tick_ms,
                                          std::string_view local_day,
                                          std::uint64_t event_id) {
  return RecordEvent(true, false, true, character_count, tick_ms, local_day,
                     event_id);
}

inline bool InputStatsStore::RecordDirect(std::uint64_t character_count,
                                          std::uint64_t tick_ms,
                                          std::string_view local_day,
                                          std::uint64_t event_id) {
  return RecordEvent(true, false, false, character_count, tick_ms, local_day,
                     event_id);
}

inline bool InputStatsStore::RecordEvent(
    bool commit, bool deletion, bool candidate, std::uint64_t character_count,
    std::uint64_t tick_ms, std::string_view local_day,
    std::uint64_t event_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!InputStatsIsValidDay(local_day)) {
    last_error_ = "invalid local day label";
    return false;
  }
  if (read_only_) {
    if (last_error_.empty())
      last_error_ = "input statistics file is read-only";
    return false;
  }
  if (!loaded_) {
    if (last_error_.empty())
      last_error_ = "input statistics file is not loaded";
    return false;
  }
  if (commit && character_count == 0)
    return true;
  if (IsReplay(event_id))
    return true;

  const std::string day(local_day);
  UpdateActiveTime(tick_ms, day);

  auto& pending_day = pending_.days[day];
  if (commit) {
    UpdatePeakWindow(tick_ms, character_count);
    std::uint64_t& day_counter = candidate ? pending_day.candidate_characters
                                           : pending_day.direct_characters;
    std::uint64_t& lifetime_counter =
        candidate ? pending_.lifetime.candidate_characters
                  : pending_.lifetime.direct_characters;
    day_counter =
        input_stats_detail::SaturatingAdd(day_counter, character_count);
    lifetime_counter =
        input_stats_detail::SaturatingAdd(lifetime_counter, character_count);
    if (peak_window_characters_ > pending_day.peak_characters_per_minute)
      pending_day.peak_characters_per_minute = peak_window_characters_;
    if (peak_window_characters_ >
        pending_.lifetime.peak_characters_per_minute)
      pending_.lifetime.peak_characters_per_minute =
          peak_window_characters_;
  } else {
    pending_day.processed_keydowns =
        input_stats_detail::SaturatingAdd(
            pending_day.processed_keydowns, 1);
    pending_.lifetime.processed_keydowns =
        input_stats_detail::SaturatingAdd(
            pending_.lifetime.processed_keydowns, 1);
    if (deletion) {
      pending_day.delete_keydowns =
          input_stats_detail::SaturatingAdd(
              pending_day.delete_keydowns, 1);
      pending_.lifetime.delete_keydowns =
          input_stats_detail::SaturatingAdd(
              pending_.lifetime.delete_keydowns, 1);
    }
  }

  RememberEvent(event_id);
  last_error_.clear();
  return true;
}

inline void InputStatsStore::UpdateActiveTime(
    std::uint64_t tick_ms, const std::string& local_day) {
  if (has_last_event_ && tick_ms > last_event_tick_) {
    const std::uint64_t delta = tick_ms - last_event_tick_;
    if (delta <= kInputStatsIdleCutoffMs) {
      pending_.days[local_day].active_milliseconds =
          input_stats_detail::SaturatingAdd(
              pending_.days[local_day].active_milliseconds, delta);
      pending_.lifetime.active_milliseconds =
          input_stats_detail::SaturatingAdd(
              pending_.lifetime.active_milliseconds, delta);
    }
    last_event_tick_ = tick_ms;
  } else if (!has_last_event_) {
    last_event_tick_ = tick_ms;
  }
  has_last_event_ = true;
}

inline void InputStatsStore::UpdatePeakWindow(
    std::uint64_t tick_ms, std::uint64_t character_count) {
  std::uint64_t bucket = tick_ms / 1000;
  if (!has_peak_bucket_) {
    peak_buckets_.fill(0);
    peak_window_characters_ = 0;
  } else if (bucket < peak_last_bucket_) {
    // Concurrent callers can deliver a slightly older tick after a newer one.
    // Keep the window intact for a short reorder; only a backward jump beyond
    // the whole window is treated as a clock reset.
    if (peak_last_bucket_ - bucket >= input_stats_detail::kPeakBuckets) {
      peak_buckets_.fill(0);
      peak_window_characters_ = 0;
    } else {
      bucket = peak_last_bucket_;
    }
  } else if (bucket > peak_last_bucket_) {
    const std::uint64_t difference = bucket - peak_last_bucket_;
    if (difference >= input_stats_detail::kPeakBuckets) {
      peak_buckets_.fill(0);
      peak_window_characters_ = 0;
    } else {
      for (std::uint64_t step = 1; step <= difference; ++step) {
        const std::size_t index = static_cast<std::size_t>(
            (peak_last_bucket_ + step) % input_stats_detail::kPeakBuckets);
        const std::uint64_t removed = peak_buckets_[index];
        peak_buckets_[index] = 0;
        peak_window_characters_ =
            removed >= peak_window_characters_
                ? 0
                : peak_window_characters_ - removed;
      }
    }
  }
  has_peak_bucket_ = true;
  peak_last_bucket_ = bucket;
  const std::size_t index =
      static_cast<std::size_t>(bucket % input_stats_detail::kPeakBuckets);
  peak_buckets_[index] = input_stats_detail::SaturatingAdd(
      peak_buckets_[index], character_count);
  peak_window_characters_ = input_stats_detail::SaturatingAdd(
      peak_window_characters_, character_count);
}

inline bool InputStatsStore::IsReplay(std::uint64_t event_id) const {
  if (event_id == 0)
    return false;
  const std::size_t count =
      replay_count_ < input_stats_detail::kReplayRingSize
          ? replay_count_
          : input_stats_detail::kReplayRingSize;
  for (std::size_t index = 0; index < count; ++index) {
    if (replay_ids_[index] == event_id)
      return true;
  }
  return false;
}

inline void InputStatsStore::RememberEvent(std::uint64_t event_id) {
  if (event_id == 0)
    return;
  replay_ids_[replay_next_] = event_id;
  replay_next_ = (replay_next_ + 1) % input_stats_detail::kReplayRingSize;
  if (replay_count_ < input_stats_detail::kReplayRingSize)
    ++replay_count_;
}

inline InputStatsSummary InputStatsStore::SummaryForDay(
    std::string_view local_day) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!InputStatsIsValidDay(local_day))
    return InputStatsSummary{};

  input_stats_detail::Totals totals;
  const auto base = base_.days.find(local_day);
  if (base != base_.days.end())
    totals = base->second;
  const auto pending = pending_.days.find(local_day);
  if (pending != pending_.days.end())
    input_stats_detail::AddTotals(&totals, pending->second);
  const auto flushing = flushing_.days.find(local_day);
  if (flushing != flushing_.days.end())
    input_stats_detail::AddTotals(&totals, flushing->second);
  return input_stats_detail::MakeSummary(std::string(local_day), totals);
}

inline InputStatsSummary InputStatsStore::LifetimeSummary() const {
  std::lock_guard<std::mutex> lock(mutex_);
  input_stats_detail::Totals totals =
      input_stats_detail::Combined(base_.lifetime, pending_.lifetime);
  input_stats_detail::AddTotals(&totals, flushing_.lifetime);
  return input_stats_detail::MakeSummary(std::string(), totals);
}

inline InputStatsSnapshot InputStatsStore::Snapshot() const {
  std::lock_guard<std::mutex> lock(mutex_);
  InputStatsSnapshot snapshot;
  std::map<std::string, input_stats_detail::Totals, std::less<>> days =
      base_.days;
  for (const auto& entry : pending_.days)
    input_stats_detail::AddTotals(&days[entry.first], entry.second);
  for (const auto& entry : flushing_.days)
    input_stats_detail::AddTotals(&days[entry.first], entry.second);
  snapshot.days.reserve(days.size());
  for (const auto& entry : days)
    snapshot.days.push_back(
        input_stats_detail::MakeSummary(entry.first, entry.second));
  input_stats_detail::Totals lifetime =
      input_stats_detail::Combined(base_.lifetime, pending_.lifetime);
  input_stats_detail::AddTotals(&lifetime, flushing_.lifetime);
  snapshot.lifetime =
      input_stats_detail::MakeSummary(std::string(), lifetime);
  return snapshot;
}

inline std::vector<InputStatsSummary> InputStatsStore::DailySummaries()
    const {
  return Snapshot().days;
}

inline bool InputStatsStore::read_only() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return read_only_;
}

inline std::string InputStatsStore::last_error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return last_error_;
}

inline std::filesystem::path InputStatsStore::path() const {
  return file_;
}

}  // namespace endfield
}  // namespace weasel

#endif  // ENDFIELD_INPUT_STATS_H
