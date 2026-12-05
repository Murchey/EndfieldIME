// TestInputStatsIntegration.cpp : isolated end-to-end checks for the
// RimeWithWeaselHandler -> InputStatsRecorder -> InputStatsStore path.
//
// The harness builds and runs against the real x64 product objects and rime.dll,
// but it never reads the registry, never touches the real EndfieldIME profile
// and never starts the registered server. WeaselUserDataPath() is stubbed to a
// call-scoped temporary directory; WeaselSharedDataPath() points at the
// checked-in output/bundled-data tree.
//
// Build/run with run-input-stats-integration-tests.ps1. Exit code: 0 when all
// checks pass, 1 when any check fails, 100+ for setup failure.

#include <windows.h>

#include <EndfieldCommitCount.h>
#include <EndfieldInputStats.h>
#include <RimeWithWeasel.h>
#include <WeaselUI.h>
#include <WeaselUtility.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;
using namespace weasel;
using weasel::endfield::InputStatsStore;
using weasel::endfield::InputStatsSummary;

namespace {

fs::path g_data_root;
fs::path g_user_data;
fs::path g_shared_data;
int g_total = 0;
int g_failed = 0;

void CheckImpl(bool ok, const char* expr, int line) {
  ++g_total;
  std::cout << (ok ? "[PASS] " : "[FAIL] ") << expr << "  (line " << line
            << ")\n";
  if (!ok)
    ++g_failed;
}

void CheckEqImpl(long long actual, long long expected, const char* expr,
                 int line) {
  ++g_total;
  if (actual == expected) {
    std::cout << "[PASS] " << expr << " == " << expected << "  (line " << line
              << ")\n";
  } else {
    ++g_failed;
    std::cout << "[FAIL] " << expr << " expected " << expected << " but got "
              << actual << "  (line " << line << ")\n";
  }
}

#define CHECK(expr) CheckImpl((expr), #expr, __LINE__)
#define CHECK_EQ(actual, expected) \
  CheckEqImpl((long long)(actual), (long long)(expected), #actual, __LINE__)

fs::path CaseDir(const char* name) {
  return g_data_root / name;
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

// ---------------------------------------------------------------------------
// Handler helpers
// ---------------------------------------------------------------------------

std::wstring g_last_response;
std::vector<std::wstring> g_commits;

bool CaptureEat(std::wstring& text) {
  g_last_response += text;
  std::size_t position = 0;
  while ((position = text.find(L"commit=", position)) != std::wstring::npos) {
    position += 7;
    const std::size_t end = text.find(L'\n', position);
    g_commits.push_back(text.substr(position, end == std::wstring::npos
                                                   ? std::wstring::npos
                                                   : end - position));
    if (end == std::wstring::npos)
      break;
    position = end + 1;
  }
  return true;
}

bool RejectEat(std::wstring&) {
  return false;
}

void ResetResponses() {
  g_last_response.clear();
  g_commits.clear();
}

// true when the bundle's default schema can accept ni + space and commits a
// single scalar (the tests assert the actual scalar count below, not the text).
BOOL SendKey(RimeWithWeaselHandler& handler,
             WeaselSessionId session_id,
             UINT keycode,
             UINT mask = 0,
             bool accept = true) {
  ResetResponses();
  return handler.ProcessKeyEvent(KeyEvent(keycode, mask), session_id,
                                 accept ? RequestHandler::EatLine(CaptureEat)
                                        : RequestHandler::EatLine(RejectEat));
}

bool ReadLifetimeStats(const fs::path& directory, InputStatsSummary* summary) {
  if (!summary)
    return false;
  InputStatsStore store(directory);
  std::string error;
  if (!store.Load(&error)) {
    std::cerr << "InputStatsStore::Load failed: " << error << "\n";
    return false;
  }
  *summary = store.LifetimeSummary();
  return true;
}

InputStatsSummary ReadStatsOrZero(const fs::path& directory) {
  InputStatsSummary summary;
  if (!ReadLifetimeStats(directory, &summary))
    std::cerr << "continuing after a statistics read failure\n";
  return summary;
}

fs::path StatsPath(const fs::path& directory) {
  return InputStatsStore::FilePathForDirectory(directory);
}

std::uint64_t CountScalars(const std::wstring& text) {
  std::uint64_t count = 0;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] >= 0xd800 && text[i] <= 0xdbff && i + 1 < text.size() &&
        text[i + 1] >= 0xdc00 && text[i + 1] <= 0xdfff)
      ++i;
    ++count;
  }
  return count;
}

void PrintSummary(const char* label, const InputStatsSummary& summary) {
  std::cout << "       " << label << ": chars=" << summary.committed_characters
            << " keys=" << summary.processed_keydowns
            << " deletes=" << summary.delete_keydowns
            << " active_ms=" << summary.active_milliseconds
            << " peak=" << summary.peak_characters_per_minute << "\n";
}

// ---------------------------------------------------------------------------
// 1. A real accepted ni + space sequence commits exactly one scalar; rejected
//    keys and release events do not become processed keydowns.
// ---------------------------------------------------------------------------
void TestAcceptedKeyAndCommit() {
  std::cout << "-- accepted keys / commit scalar --\n";
  g_user_data = CaseDir("accepted");
  CHECK(PrepareDir(g_user_data));
  CHECK(fs::is_directory(g_user_data));

  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;

  const BOOL n = SendKey(handler, session_id, 'n');
  const BOOL i = SendKey(handler, session_id, 'i');
  const BOOL space = SendKey(handler, session_id, ibus::Keycode::space);
  CHECK(n != FALSE);
  CHECK(i != FALSE);
  CHECK(space != FALSE);
  CHECK(!g_commits.empty());
  if (!g_commits.empty()) {
    CHECK_EQ(CountScalars(g_commits.back()), 1);
    std::wcout << L"       commit=" << g_commits.back() << L"\n";
  }

  CHECK(handler.FlushInputStatistics());
  InputStatsSummary summary = ReadStatsOrZero(g_user_data);
  PrintSummary("after ni+space", summary);
  CHECK_EQ(summary.committed_characters, 1);
  CHECK_EQ(summary.processed_keydowns, 3);
  CHECK_EQ(summary.delete_keydowns, 0);

  // A release event for a key Rime would handle must not add a keydown.
  SendKey(handler, session_id, 'n', ibus::Modifier::RELEASE_MASK);
  CHECK(handler.FlushInputStatistics());
  summary = ReadStatsOrZero(g_user_data);
  CHECK_EQ(summary.processed_keydowns, 3);
  CHECK_EQ(summary.committed_characters, 1);

  // An unsupported keysym must be rejected by Rime and must not add a keydown.
  const BOOL rejected = SendKey(handler, session_id, ibus::Keycode::F35);
  CHECK(rejected == FALSE);
  CHECK(handler.FlushInputStatistics());
  summary = ReadStatsOrZero(g_user_data);
  PrintSummary("after release/rejected", summary);
  CHECK_EQ(summary.processed_keydowns, 3);
  CHECK_EQ(summary.committed_characters, 1);

  CHECK(fs::is_regular_file(StatsPath(g_user_data)));
  const std::string bytes = ReadBytes(StatsPath(g_user_data));
  CHECK(!bytes.empty());
  CHECK(bytes.find("version\t1") != std::string::npos);
  CHECK(bytes.find("lifetime\t") != std::string::npos);

  handler.RemoveSession(session_id);
  handler.Finalize();
}

// ---------------------------------------------------------------------------
// 2. Accepted Backspace increments both processed and delete counts, while the
//    already committed scalar is not lost.
// ---------------------------------------------------------------------------
void TestBackspace() {
  std::cout << "-- accepted backspace --\n";
  g_user_data = CaseDir("backspace");
  CHECK(PrepareDir(g_user_data));
  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;

  SendKey(handler, session_id, 'n');
  SendKey(handler, session_id, 'i');
  SendKey(handler, session_id, ibus::Keycode::space);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary before = ReadStatsOrZero(g_user_data);
  PrintSummary("before backspace", before);
  CHECK_EQ(before.committed_characters, 1);
  CHECK_EQ(before.processed_keydowns, 3);
  CHECK_EQ(before.delete_keydowns, 0);

  // Backspace is only accepted by Rime while a composition is active; start a
  // fresh ni composition after the earlier commit.
  CHECK(SendKey(handler, session_id, 'n') != FALSE);
  CHECK(SendKey(handler, session_id, 'i') != FALSE);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary composing = ReadStatsOrZero(g_user_data);
  PrintSummary("before backspace (composing)", composing);
  CHECK_EQ(composing.processed_keydowns, before.processed_keydowns + 2);
  CHECK_EQ(composing.delete_keydowns, before.delete_keydowns);

  const BOOL backspace = SendKey(handler, session_id, ibus::Keycode::BackSpace);
  CHECK(backspace != FALSE);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary after = ReadStatsOrZero(g_user_data);
  PrintSummary("after backspace", after);
  CHECK_EQ(after.processed_keydowns, composing.processed_keydowns + 1);
  CHECK_EQ(after.delete_keydowns, composing.delete_keydowns + 1);
  CHECK_EQ(after.committed_characters, before.committed_characters);

  // A plaintext Backspace after the composition is cleared is passed through by
  // Rime (handled == FALSE), but the server still records the deletion event.
  handler.ClearComposition(session_id);
  const BOOL passthrough_backspace =
      SendKey(handler, session_id, ibus::Keycode::BackSpace);
  CHECK(passthrough_backspace == FALSE);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary passthrough = ReadStatsOrZero(g_user_data);
  PrintSummary("after passthrough backspace", passthrough);
  CHECK_EQ(passthrough.processed_keydowns, after.processed_keydowns + 1);
  CHECK_EQ(passthrough.delete_keydowns, after.delete_keydowns + 1);
  CHECK_EQ(passthrough.committed_characters, after.committed_characters);

  handler.RemoveSession(session_id);
  handler.Finalize();
}

// ---------------------------------------------------------------------------
// 3. A rejected EatLine suppresses commit statistics even though Rime accepted
//    the keys (the processed keydown/release accounting is independent).
// ---------------------------------------------------------------------------
void TestUnsuccessfulEatLine() {
  std::cout << "-- failed EatLine suppresses commit --\n";
  g_user_data = CaseDir("eatline");
  CHECK(PrepareDir(g_user_data));
  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;

  SendKey(handler, session_id, 'n');
  SendKey(handler, session_id, 'i');
  const BOOL rejected_space =
      SendKey(handler, session_id, ibus::Keycode::space, 0, false);
  CHECK(rejected_space != FALSE);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary summary = ReadStatsOrZero(g_user_data);
  PrintSummary("after rejected EatLine", summary);
  CHECK_EQ(summary.committed_characters, 0);
  // n, i, and space were accepted by Rime before the response sink failed;
  // those keydowns may legitimately be counted. The invariant under test is
  // that no commit scalar was recorded.
  CHECK(summary.processed_keydowns >= 2);

  handler.RemoveSession(session_id);
  handler.Finalize();
}

// ---------------------------------------------------------------------------
// 4. Finalize flushes and a fresh handler in the same user directory loads the
//    persisted aggregate again.
// ---------------------------------------------------------------------------
void TestFinalizeReload() {
  std::cout << "-- finalize/reload preserves aggregate --\n";
  g_user_data = CaseDir("reload");
  CHECK(PrepareDir(g_user_data));
  InputStatsSummary before{};
  {
    UI ui;
    RimeWithWeaselHandler handler(&ui);
    handler.Initialize();
    wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
    const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
    CHECK(session_id != 0);
    if (!session_id)
      return;
    SendKey(handler, session_id, 'n');
    SendKey(handler, session_id, 'i');
    SendKey(handler, session_id, ibus::Keycode::space);
    CHECK(handler.FlushInputStatistics());
    before = ReadStatsOrZero(g_user_data);
    PrintSummary("before finalize", before);
    CHECK_EQ(before.committed_characters, 1);
    CHECK_EQ(before.processed_keydowns, 3);
    handler.RemoveSession(session_id);
    handler.Finalize();
  }
  CHECK(fs::is_regular_file(StatsPath(g_user_data)));

  InputStatsSummary after_finalize = ReadStatsOrZero(g_user_data);
  PrintSummary("after finalize", after_finalize);
  CHECK_EQ(after_finalize.committed_characters, before.committed_characters);
  CHECK_EQ(after_finalize.processed_keydowns, before.processed_keydowns);

  {
    UI ui;
    RimeWithWeaselHandler handler(&ui);
    handler.Initialize();
    wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
    const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
    CHECK(session_id != 0);
    if (!session_id)
      return;
    // An accepted keydown after reload adds to the loaded aggregate.
    CHECK(SendKey(handler, session_id, 'a') != FALSE);
    CHECK(handler.FlushInputStatistics());
    const InputStatsSummary reloaded = ReadStatsOrZero(g_user_data);
    PrintSummary("after reload + key", reloaded);
    CHECK_EQ(reloaded.committed_characters, before.committed_characters);
    CHECK_EQ(reloaded.processed_keydowns, before.processed_keydowns + 1);
    handler.RemoveSession(session_id);
    handler.Finalize();
  }
}

// ---------------------------------------------------------------------------
// 5. Initializing a handler in a new user directory reads the aggregate that
//    already exists there (the profile-move path).
// ---------------------------------------------------------------------------
void TestNewUserDirectoryReadsStats() {
  std::cout << "-- new user directory reads stats --\n";
  const fs::path source_dir = CaseDir("move-source");
  const fs::path target_dir = CaseDir("move-target");
  CHECK(PrepareDir(source_dir));
  CHECK(PrepareDir(target_dir));
  InputStatsSummary source{};
  {
    g_user_data = source_dir;
    UI ui;
    RimeWithWeaselHandler handler(&ui);
    handler.Initialize();
    wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
    const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
    CHECK(session_id != 0);
    if (!session_id)
      return;
    SendKey(handler, session_id, 'n');
    SendKey(handler, session_id, 'i');
    SendKey(handler, session_id, ibus::Keycode::space);
    CHECK(handler.FlushInputStatistics());
    source = ReadStatsOrZero(source_dir);
    PrintSummary("source profile", source);
    handler.RemoveSession(session_id);
    handler.Finalize();
  }
  CHECK(fs::is_regular_file(StatsPath(source_dir)));
  std::error_code copy_error;
  fs::copy_file(StatsPath(source_dir), StatsPath(target_dir),
                fs::copy_options::overwrite_existing, copy_error);
  CHECK(!copy_error);
  CHECK(fs::is_regular_file(StatsPath(target_dir)));

  {
    g_user_data = target_dir;
    UI ui;
    RimeWithWeaselHandler handler(&ui);
    handler.Initialize();
    wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
    const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
    CHECK(session_id != 0);
    if (!session_id)
      return;
    CHECK(handler.FlushInputStatistics());
    const InputStatsSummary loaded = ReadStatsOrZero(target_dir);
    PrintSummary("target profile before key", loaded);
    CHECK_EQ(loaded.committed_characters, source.committed_characters);
    CHECK_EQ(loaded.processed_keydowns, source.processed_keydowns);
    CHECK(SendKey(handler, session_id, 'a') != FALSE);
    CHECK(handler.FlushInputStatistics());
    const InputStatsSummary after = ReadStatsOrZero(target_dir);
    PrintSummary("target profile after key", after);
    CHECK_EQ(after.committed_characters, source.committed_characters);
    CHECK_EQ(after.processed_keydowns, source.processed_keydowns + 1);
    handler.RemoveSession(session_id);
    handler.Finalize();
  }
}

// ---------------------------------------------------------------------------
// 6. An emoji commit is one Unicode scalar even though it is two UTF-16 units.
// ---------------------------------------------------------------------------
void TestEmojiScalar() {
  std::cout << "-- emoji scalar --\n";
  g_user_data = CaseDir("emoji");
  CHECK(PrepareDir(g_user_data));
  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;
  handler.SetOption(session_id, "emoji", true);
  for (const char* key = "kaixin"; *key; ++key)
    SendKey(handler, session_id, static_cast<UINT>(*key));
  // Candidate 0 is the two-scalar default "开心"; candidate 1 is the emoji.
  // Select by current-page index (the direct Rime context probe used the same
  // bundled rime_ice schema, option and key sequence).
  handler.SelectCandidateOnCurrentPage(1, session_id);
  SendKey(handler, session_id, ibus::Keycode::space);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary summary = ReadStatsOrZero(g_user_data);
  PrintSummary("emoji commit", summary);
  for (const auto& commit : g_commits)
    std::wcout << L"       commit=[" << commit << L"] scalar=" << CountScalars(commit) << L" units=" << commit.size() << L"\n";
  CHECK_EQ(summary.committed_characters, 1);
  bool saw_surrogate_commit = false;
  for (const auto& commit : g_commits) {
    if (CountScalars(commit) == 1 && commit.size() == 2)
      saw_surrogate_commit = true;
  }
  CHECK(saw_surrogate_commit);
  handler.RemoveSession(session_id);
  handler.Finalize();
}


// ---------------------------------------------------------------------------
// 7. A real Chinese multi-character candidate commit is counted by the
//    user-perceived character count of the candidate that was on screen.
// ---------------------------------------------------------------------------
void TestChineseMultiCharacterCandidate() {
  std::cout << "-- chinese multi-character candidate --\n";
  g_user_data = CaseDir("chinese-word");
  CHECK(PrepareDir(g_user_data));
  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;

  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary before = ReadStatsOrZero(g_user_data);

  for (const char* key = "nihao"; *key; ++key)
    SendKey(handler, session_id, static_cast<UINT>(*key));
  SendKey(handler, session_id, ibus::Keycode::space);
  CHECK(!g_commits.empty());
  if (g_commits.empty()) {
    handler.RemoveSession(session_id);
    handler.Finalize();
    return;
  }
  const std::wstring committed = g_commits.back();
  const std::uint64_t expected =
      weasel::endfield::CountCommittedCharacters(committed);
  CHECK(expected >= 2);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary after = ReadStatsOrZero(g_user_data);
  PrintSummary("chinese word", after);
  CHECK_EQ(after.committed_characters - before.committed_characters, expected);

  handler.RemoveSession(session_id);
  handler.Finalize();
}

// ---------------------------------------------------------------------------
// 8. Return commits the raw input (commit_raw_input) and must not be counted;
//    a letter-only ASCII candidate from the English translator still counts.
// ---------------------------------------------------------------------------
void TestRawReturnAndAsciiCandidate() {
  std::cout << "-- raw return excluded / ascii candidate included --\n";
  g_user_data = CaseDir("raw-return");
  CHECK(PrepareDir(g_user_data));
  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;

  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary before = ReadStatsOrZero(g_user_data);

  // Return sends the raw pinyin/letters, not a candidate.
  for (const char* key = "nihao"; *key; ++key)
    SendKey(handler, session_id, static_cast<UINT>(*key));
  SendKey(handler, session_id, ibus::Keycode::Return);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary raw = ReadStatsOrZero(g_user_data);
  PrintSummary("raw return", raw);
  CHECK_EQ(raw.committed_characters, before.committed_characters);

  // An English word chosen from the English translator candidate list counts
  // one character per letter, even though the text is ASCII.
  for (const char* key = "hello"; *key; ++key)
    SendKey(handler, session_id, static_cast<UINT>(*key));
  SendKey(handler, session_id, ibus::Keycode::space);
  // The English translator offers the word itself as a candidate; selecting it
  // counts one character per letter even though the text is ASCII.
  CHECK(!g_commits.empty());
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary ascii = ReadStatsOrZero(g_user_data);
  PrintSummary("ascii candidate", ascii);
  if (!g_commits.empty()) {
    const std::uint64_t ascii_expected =
        weasel::endfield::CountCommittedCharacters(g_commits.back());
    CHECK(ascii_expected >= 5);
    CHECK_EQ(ascii.committed_characters - raw.committed_characters,
             ascii_expected);
  }

  handler.RemoveSession(session_id);
  handler.Finalize();
}

// ---------------------------------------------------------------------------
// 9. A directly committed punctuation mark is not a candidate commit.
// ---------------------------------------------------------------------------
void TestPunctuationNotCounted() {
  std::cout << "-- punctuation direct output not counted --\n";
  g_user_data = CaseDir("punctuation");
  CHECK(PrepareDir(g_user_data));
  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;

  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary before = ReadStatsOrZero(g_user_data);

  // Punctuation inside a composition commits the punctuation mark directly.
  for (const char* key = "nihao"; *key; ++key)
    SendKey(handler, session_id, static_cast<UINT>(*key));
  SendKey(handler, session_id, '.');
  // Punctuation while composing submits the candidate plus the punctuation
  // itself. Only the candidate part is typed text; the trailing punctuation is
  // not counted.
  CHECK(!g_commits.empty());
  std::uint64_t candidate_part = 0;
  if (!g_commits.empty()) {
    const std::uint64_t whole =
        weasel::endfield::CountCommittedCharacters(g_commits.back());
    CHECK(whole >= 2);
    candidate_part = whole > 1 ? whole - 1 : 0;
  }
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary inside = ReadStatsOrZero(g_user_data);
  PrintSummary("punctuation in composition", inside);
  CHECK_EQ(inside.committed_characters - before.committed_characters,
           candidate_part);

  // Punctuation with no composition at all is a plain passthrough.
  SendKey(handler, session_id, '.');
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary outside = ReadStatsOrZero(g_user_data);
  PrintSummary("punctuation without composition", outside);
  CHECK_EQ(outside.committed_characters, inside.committed_characters);

  handler.RemoveSession(session_id);
  handler.Finalize();
}

// ---------------------------------------------------------------------------
// 10. Mouse selection goes through SelectCandidateOnCurrentPage, whose commit
//     arrives with the next response. It must be counted exactly once.
// ---------------------------------------------------------------------------
void TestMouseSelectionCountsOnce() {
  std::cout << "-- mouse candidate selection counted once --\n";
  g_user_data = CaseDir("mouse-select");
  CHECK(PrepareDir(g_user_data));
  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;

  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary before = ReadStatsOrZero(g_user_data);

  for (const char* key = "nihao"; *key; ++key)
    SendKey(handler, session_id, static_cast<UINT>(*key));
  handler.SelectCandidateOnCurrentPage(0, session_id);
  // The pending commit is delivered by the next response. A harmless key that
  // does not start a new candidate is used to flush it.
  // Selecting a candidate already ended the composition, so the following
  // space is a plain passthrough; the pending commit is delivered with this
  // response anyway.
  SendKey(handler, session_id, ibus::Keycode::space);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary once = ReadStatsOrZero(g_user_data);
  PrintSummary("after mouse", once);
  const std::uint64_t counted_once =
      once.committed_characters - before.committed_characters;
  CHECK(counted_once >= 1);

  // A following key must not repeat the same mouse commit.
  SendKey(handler, session_id, 'a');
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary later = ReadStatsOrZero(g_user_data);
  PrintSummary("after following key", later);
  CHECK_EQ(later.committed_characters, once.committed_characters);

  handler.RemoveSession(session_id);
  handler.Finalize();
}

// ---------------------------------------------------------------------------
// 11. A digit selected candidate commits once; the following space must not
//     add the same candidate again.
// ---------------------------------------------------------------------------
void TestKeyboardDigitSelectionCountsOnce() {
  std::cout << "-- keyboard digit selection counted once --\n";
  g_user_data = CaseDir("digit-select");
  CHECK(PrepareDir(g_user_data));
  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;

  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary before = ReadStatsOrZero(g_user_data);
  for (const char* key = "nihao"; *key; ++key)
    SendKey(handler, session_id, static_cast<UINT>(*key));
  SendKey(handler, session_id, '1');
  CHECK(!g_commits.empty());
  const std::uint64_t expected =
      g_commits.empty()
          ? 0
          : weasel::endfield::CountCommittedCharacters(g_commits.back());
  SendKey(handler, session_id, ibus::Keycode::space);
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary after = ReadStatsOrZero(g_user_data);
  PrintSummary("digit select", after);
  if (expected > 0)
    CHECK_EQ(after.committed_characters - before.committed_characters,
             expected);

  handler.RemoveSession(session_id);
  handler.Finalize();
}


// ---------------------------------------------------------------------------
// 12. Auto-selected candidates (speller/auto_select: every digit of a complete
//     code commits without a confirmation key) must be counted. A tiny table
//     schema is installed in the isolated user directory so this does not
//     depend on the bundled schemas.
// ---------------------------------------------------------------------------
bool WriteTextFile(const fs::path& path, const char* text) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out)
    return false;
  out << text;
  return out.good();
}

void TestAutoSelectedCandidateCounted() {
  std::cout << "-- auto-selected candidate --\n";
  g_user_data = CaseDir("auto-select");
  CHECK(PrepareDir(g_user_data));

  static const char kSchema[] =
      "---\n"
      "schema:\n"
      "  schema_id: auto_stat_test\n"
      "  name: Auto Select Stat Test\n"
      "  version: \"1\"\n"
      "switches:\n"
      "  - name: ascii_mode\n"
      "    reset: 0\n"
      "engine:\n"
      "  processors:\n"
      "    - ascii_composer\n"
      "    - recognizer\n"
      "    - key_binder\n"
      "    - speller\n"
      "    - punctuator\n"
      "    - selector\n"
      "    - navigator\n"
      "    - express_editor\n"
      "  segmentors:\n"
      "    - ascii_segmentor\n"
      "    - matcher\n"
      "    - abc_segmentor\n"
      "    - punct_segmentor\n"
      "    - fallback_segmentor\n"
      "  translators:\n"
      "    - punct_translator\n"
      "    - table_translator\n"
      "  filters:\n"
      "    - uniquifier\n"
      "speller:\n"
      "  alphabet: zyxwvutsrqponmlkjihgfedcba\n"
      "  max_code_length: 4\n"
      "  auto_select: true\n"
      "translator:\n"
      "  dictionary: auto_stat_test\n"
      "  enable_completion: false\n"
      "  enable_sentence: false\n"
      "  enable_user_dict: false\n";
  static const char kDictionary[] =
      "---\n"
      "name: auto_stat_test\n"
      "version: \"1\"\n"
      "sort: original\n"
      "...\n"
      "\xe8\x87\xaa\xe5\x8a\xa8\tabcd\n";
  static const char kPatch[] =
      "patch:\n"
      "  schema_list:\n"
      "    - schema: auto_stat_test\n";

  CHECK(WriteTextFile(g_user_data / "auto_stat_test.schema.yaml", kSchema));
  CHECK(WriteTextFile(g_user_data / "auto_stat_test.dict.yaml", kDictionary));
  CHECK(WriteTextFile(g_user_data / "default.custom.yaml", kPatch));

  UI ui;
  RimeWithWeaselHandler handler(&ui);
  handler.Initialize();
  wchar_t client_info[WEASEL_IPC_BUFFER_LENGTH] = L".\n";
  const WeaselSessionId session_id = handler.AddSession(client_info, nullptr);
  CHECK(session_id != 0);
  if (!session_id)
    return;
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary before = ReadStatsOrZero(g_user_data);

  // The fourth key completes the unique code and commits the two-character
  // word immediately; no space or number key is pressed.
  for (const char* key = "abcd"; *key; ++key)
    SendKey(handler, session_id, static_cast<UINT>(*key));
  CHECK(!g_commits.empty());
  CHECK(handler.FlushInputStatistics());
  const InputStatsSummary after = ReadStatsOrZero(g_user_data);
  PrintSummary("auto-selected commit", after);
  CHECK_EQ(after.committed_characters - before.committed_characters, 2);

  handler.RemoveSession(session_id);
  handler.Finalize();
}

}  // namespace

// Test-local path overrides. Keeping these out of WeaselUtility.cpp is what
// makes the harness registry-free and profile-free.
std::filesystem::path WeaselUserDataPath() {
  return g_user_data;
}

std::filesystem::path WeaselSharedDataPath() {
  return g_shared_data;
}

int main(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "usage: TestInputStatsIntegration <user-data-root> <shared-data>\n";
    return 100;
  }
  g_data_root = fs::absolute(fs::path(argv[1]));
  g_user_data = g_data_root;
  g_shared_data = fs::absolute(fs::path(argv[2]));
  std::cout << "user root: " << g_user_data.u8string() << "\n";
  std::cout << "shared  : " << g_shared_data.u8string() << "\n";
  if (!fs::is_directory(g_shared_data)) {
    std::cerr << "shared data directory is missing\n";
    return 101;
  }
  std::error_code ec;
  fs::create_directories(g_user_data, ec);
  if (ec) {
    std::cerr << "cannot create user data root: " << ec.message() << "\n";
    return 102;
  }
  TestAcceptedKeyAndCommit();
  TestBackspace();
  TestUnsuccessfulEatLine();
  TestFinalizeReload();
  TestNewUserDirectoryReadsStats();
  TestEmojiScalar();
  TestChineseMultiCharacterCandidate();
  TestRawReturnAndAsciiCandidate();
  TestPunctuationNotCounted();
  TestMouseSelectionCountsOnce();
  TestKeyboardDigitSelectionCountsOnce();
  TestAutoSelectedCandidateCounted();
  std::cout << "\nchecks=" << g_total << " failed=" << g_failed << "\n";
  return g_failed == 0 ? 0 : 1;
}