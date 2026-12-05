// Standalone regression coverage for include/EndfieldUserData.h.
//
// These tests only create disposable folders under %TEMP%. They deliberately
// never open the EndfieldIME registry key, so running them cannot change the
// installed user-data directory.

#include <EndfieldUserData.h>

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace weasel::userdata;

namespace {

int g_failures = 0;

void Check(bool condition, const wchar_t* label) {
  if (!condition) {
    ++g_failures;
    std::wcerr << L"FAIL: " << label << L"\n";
  } else {
    std::wcout << L"ok:   " << label << L"\n";
  }
}

void WriteText(const fs::path& path, const std::string& text) {
  std::ofstream out(path, std::ios::binary);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string ReadText(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

std::size_t CountEntries(const fs::path& directory) {
  std::size_t count = 0;
  for (fs::directory_iterator it(directory), end; it != end; ++it)
    ++count;
  return count;
}

fs::path TempRoot() {
  wchar_t temp[MAX_PATH] = {0};
  GetTempPathW(_countof(temp), temp);
  const fs::path root =
      fs::path(temp) / (L"EndfieldIME-userdata-test-" +
                        std::to_wstring(GetCurrentProcessId()) + L"-" +
                        std::to_wstring(GetTickCount64()));
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);
  return root;
}

bool BuildSampleProfile(const fs::path& source) {
  std::error_code ec;
  fs::create_directories(source / L"build", ec);
  fs::create_directories(source / L"logs", ec);
  fs::create_directories(source / L"sync", ec);
  fs::create_directories(source / L"luna_pinyin.userdb", ec);
  fs::create_directories(source / L"fonts", ec);
  fs::create_directories(source / L"lua", ec);
  WriteText(source / L"default.custom.yaml", "patch:\n  schema_list: []\n");
  WriteText(source / L"luna_pinyin.userdb" / L"CURRENT", "MANIFEST-000001\n");
  WriteText(source / L"luna_pinyin.userdb" / L"000001.ldb", "userdb-bytes");
  WriteText(source / L"luna_pinyin.userdb" / L"LOG", "leveldb log\n");
  WriteText(source / L"fonts" / L"sample.ttf", "font-bytes");
  WriteText(source / L"lua" / L"helper.lua", "return true\n");
  WriteText(source / L"custom.bin", "opaque-user-bytes");
  WriteText(source / L"endfield.log", "generated log\n");
  WriteText(source / L"build" / L"cache.bin", "compiled cache\n");
  WriteText(source / L"logs" / L"session.log", "generated log\n");
  WriteText(source / L"sync" / L"snapshot.txt", "derived snapshot\n");
  return !ec;
}

}  // namespace

int wmain() {
  const fs::path root = TempRoot();
  const fs::path source = root / L"source";
  const fs::path destination = root / L"destination";
  std::error_code ec;
  fs::create_directories(source, ec);
  if (!BuildSampleProfile(source)) {
    std::wcerr << L"FAIL: could not create sample profile\n";
    fs::remove_all(root);
    return 2;
  }

  MovePlan plan;
  std::wstring error;
  const bool planned = BuildMovePlan(source, destination, &plan, &error);
  Check(planned, L"build plan for a fresh destination");
  if (!planned)
    std::wcerr << L"  error: " << error << L"\n";
  Check(plan.file_count == 7, L"copies configs, word db, fonts and unknown data");
  Check(plan.user_dictionary_count == 3, L"counts leveldb files in the word db");
  Check(plan.font_count == 1, L"counts font files");
  Check(plan.skipped_count == 4, L"skips build/logs/sync plus generated log");
  Check(!plan.destination_existed, L"records a newly created destination");

  const bool copied = ExecuteMovePlan(plan, &error);
  Check(copied, L"executes the copy plan");
  if (!copied)
    std::wcerr << L"  error: " << error << L"\n";
  Check(fs::exists(destination / L"default.custom.yaml"),
        L"new location has the config");
  Check(ReadText(destination / L"luna_pinyin.userdb" / L"000001.ldb") ==
            "userdb-bytes",
        L"new location has the word db bytes");
  Check(fs::exists(destination / L"fonts" / L"sample.ttf"),
        L"new location has the font");
  Check(fs::exists(destination / L"lua" / L"helper.lua"),
        L"new location has user scripts");
  Check(fs::exists(destination / L"custom.bin"),
        L"new location keeps unknown user data");
  Check(!fs::exists(destination / L"build"), L"does not copy the build cache");
  Check(!fs::exists(destination / L"logs"), L"does not copy logs");
  Check(!fs::exists(destination / L"sync"), L"does not copy sync snapshots");
  Check(!fs::exists(destination / L"endfield.log"),
        L"does not copy a top-level generated log");
  Check(fs::exists(source / L"build" / L"cache.bin"),
        L"source profile is preserved");

  std::wstring cleanup_error;
  Check(RemoveMovePlanCopies(plan, &cleanup_error),
        L"removes only the copied destination");
  Check(!cleanup_error.empty() || !fs::exists(destination),
        L"destination is gone after rollback cleanup");
  Check(fs::exists(source / L"default.custom.yaml") &&
            fs::exists(source / L"luna_pinyin.userdb" / L"000001.ldb"),
        L"rollback leaves the original profile intact");

  // Reject a non-empty destination instead of merging two profiles.
  const fs::path occupied = root / L"occupied";
  fs::create_directories(occupied, ec);
  WriteText(occupied / L"keep.txt", "keep");
  MovePlan rejected;
  error.clear();
  Check(!BuildMovePlan(source, occupied, &rejected, &error),
        L"rejects a non-empty destination");
  Check(ReadText(occupied / L"keep.txt") == "keep",
        L"non-empty destination is untouched");

  // Reject nesting in either direction.
  MovePlan nested;
  error.clear();
  Check(!BuildMovePlan(source, source / L"inside", &nested, &error),
        L"rejects a destination inside the source");
  error.clear();
  Check(!BuildMovePlan(source, root, &nested, &error),
        L"rejects a destination that contains the source");
  error.clear();
  Check(!BuildMovePlan(source, source, &nested, &error),
        L"rejects the same directory");

  // An empty pre-existing destination is accepted and left behind on rollback.
  const fs::path empty_destination = root / L"empty-destination";
  fs::create_directories(empty_destination, ec);
  MovePlan empty_plan;
  error.clear();
  Check(BuildMovePlan(source, empty_destination, &empty_plan, &error),
        L"accepts an empty existing destination");
  Check(empty_plan.destination_existed,
        L"records an existing empty destination");
  Check(ExecuteMovePlan(empty_plan, &error),
        L"copies into an empty existing destination");
  std::wstring empty_cleanup;
  Check(RemoveMovePlanCopies(empty_plan, &empty_cleanup),
        L"cleans files from an existing destination");
  Check(fs::exists(empty_destination) &&
            CountEntries(empty_destination) == 0,
        L"keeps the pre-existing empty destination folder");

  // A file that appears after planning must not be overwritten or deleted.
  const fs::path racing_destination = root / L"racing-destination";
  MovePlan racing_plan;
  error.clear();
  Check(BuildMovePlan(source, racing_destination, &racing_plan, &error),
        L"plans a racing destination");
  fs::create_directories(racing_destination, ec);
  WriteText(racing_destination / L"default.custom.yaml", "foreign");
  std::wstring race_error;
  Check(!ExecuteMovePlan(racing_plan, &race_error),
        L"refuses to overwrite a file created after planning");
  Check(ReadText(racing_destination / L"default.custom.yaml") == "foreign",
        L"leaves the foreign file intact");

  // Directory writability helper creates nested folders and removes its probe.
  const fs::path created = root / L"created" / L"nested";
  EnsureDirectoryOptions create_options;
  create_options.allow_non_empty = false;
  const auto created_result = EnsureWritableDirectory(created, create_options);
  Check(created_result.ok && created_result.created,
        L"creates and verifies a writable user folder");
  Check(fs::exists(created) && CountEntries(created) == 0,
        L"write probe cleans up after itself");

  const fs::path file_path = root / L"plain-file";
  WriteText(file_path, "not a directory");
  const auto file_result = EnsureWritableDirectory(file_path, create_options);
  Check(!file_result.ok, L"rejects a file path as a user folder");

  EnsureDirectoryOptions non_empty_options;
  non_empty_options.allow_non_empty = false;
  const auto non_empty_result =
      EnsureWritableDirectory(occupied, non_empty_options);
  Check(!non_empty_result.ok, L"rejects non-empty destination for a move");

  // Pure classification checks.
  Check(ClassifyProfileEntry(L"default.custom.yaml", false) ==
            ProfileEntryKind::Configuration,
        L"classifies YAML as configuration");
  Check(ClassifyProfileEntry(L"rime.userdb", true) ==
            ProfileEntryKind::UserDictionary,
        L"classifies a userdb folder as a word db");
  Check(ClassifyProfileEntry(L"fonts", true) == ProfileEntryKind::Font,
        L"classifies the fonts folder");
  Check(ClassifyProfileEntry(L"build", true) ==
            ProfileEntryKind::GeneratedCache,
        L"classifies build as a generated cache");

  fs::remove_all(root, ec);
  if (g_failures) {
    std::wcerr << g_failures << L" checks failed\n";
    return 1;
  }
  std::wcout << L"all user-data helper checks passed\n";
  return 0;
}
