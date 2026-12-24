#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <algorithm>
#include <charconv>
#include <string_view>
#include <rime_api.h>
#include <WeaselUtility.h>
#include "ManagementService.h"
#include "EndfieldSettingsWindow.h"

static std::filesystem::path user_dir, shared_dir;
std::filesystem::path WeaselUserDataPath() { return user_dir; }
std::filesystem::path WeaselSharedDataPath() { return shared_dir; }
std::string GetCustomResource(const char* name, const char* type) {
  HRSRC resource = FindResourceA(nullptr, name, type);
  HGLOBAL loaded = resource ? LoadResource(nullptr, resource) : nullptr;
  const char* bytes = loaded ? static_cast<const char*>(LockResource(loaded)) : nullptr;
  return bytes ? std::string(bytes, SizeofResource(nullptr, resource)) : std::string();
}

namespace {

// Test-local reader for the literal flat patch key. It is deliberately not the
// production parser: this checks the exact bytes the appearance save wrote,
// including the quoted form the Rime custom-settings writer emits.
struct FlatPatchPageSize {
  bool present = false;
  int value = -1;
};

FlatPatchPageSize ReadFlatPatchPageSize(const std::string& text) {
  std::string_view yaml(text);
  bool in_patch = false;
  int indent = -1;
  const auto trim = [](std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return std::string_view{};
    return value.substr(first, value.find_last_not_of(" \t\r") - first + 1);
  };
  for (size_t pos = 0; pos < yaml.size();) {
    auto end = yaml.find('\n', pos);
    if (end == std::string_view::npos) end = yaml.size();
    std::string_view line = yaml.substr(pos, end - pos);
    pos = end + 1;
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    size_t spaces = 0;
    while (spaces < line.size() &&
           (line[spaces] == ' ' || line[spaces] == '\t'))
      ++spaces;
    const std::string_view entry = trim(line.substr(spaces));
    if (entry.empty() || entry.front() == '#') continue;
    if (!in_patch) {
      if (spaces == 0 && entry == "patch:") in_patch = true;
      continue;
    }
    if (spaces == 0) break;
    if (indent < 0) indent = static_cast<int>(spaces);
    if (static_cast<int>(spaces) != indent) continue;
    std::string_view key, value;
    if (entry.front() == '"' || entry.front() == '\'') {
      const char quote = entry.front();
      const auto close = entry.find(quote, 1);
      if (close == std::string_view::npos) continue;
      key = entry.substr(1, close - 1);
      value = trim(entry.substr(close + 1));
      if (value.empty() || value.front() != ':') continue;
      value = trim(value.substr(1));
    } else {
      const auto colon = entry.find(':');
      if (colon == std::string_view::npos) continue;
      key = trim(entry.substr(0, colon));
      value = trim(entry.substr(colon + 1));
    }
    if (key != "menu/page_size") continue;
    const auto hash = value.find('#');
    if (hash != std::string_view::npos) value = trim(value.substr(0, hash));
    if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') ||
                              (value.front() == '\'' && value.back() == '\'')))
      value = value.substr(1, value.size() - 2);
    int parsed = -1;
    const auto result =
        std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} ||
        result.ptr != value.data() + value.size())
      return {true, -1};
    return {true, parsed};
  }
  return {};
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc < 4) return 2;
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  shared_dir = std::filesystem::absolute(argv[1]);
  user_dir = std::filesystem::absolute(argv[2]);
  std::filesystem::create_directories(user_dir / L"build");
  for (const auto* name : {L"weasel.yaml", L"default.yaml"}) {
    std::filesystem::copy_file(shared_dir / name, user_dir / L"build" / name,
                              std::filesystem::copy_options::overwrite_existing);
  }
  for (const auto* name : {L"default.custom.yaml", L"weasel.custom.yaml"})
    if (!std::filesystem::exists(user_dir / name))
      std::ofstream(user_dir / name) << "patch: {}\n";
  const std::wstring mode = argv[3];
  if (mode.rfind(L"--migration-", 0) == 0) {
    std::ofstream custom(user_dir / L"default.custom.yaml");
    custom << "patch:\n  schema_list:\n";
    if (mode != L"--migration-valid") custom << "    - schema: luna_pinyin\n";
    if (mode != L"--migration-stale") custom << "    - schema: rime_ice\n";
    custom << "  menu/page_size: 7\n";
  }
  const auto shared = shared_dir.u8string(), user = user_dir.u8string();
  const auto logs = (user_dir / L"logs").u8string();
  std::filesystem::create_directories(user_dir / L"logs");
  RIME_STRUCT(RimeTraits, traits);
  traits.shared_data_dir = shared.c_str();
  traits.user_data_dir = user.c_str();
  traits.prebuilt_data_dir = shared.c_str();
  traits.app_name = "endfield.ui.verification";
  traits.log_dir = logs.c_str();
  auto* rime = rime_get_api();
  rime->setup(&traits);
  rime->deployer_initialize(nullptr);
  using namespace weasel::deployer;
  ManagementCenterCallbacks callbacks;
  callbacks.user_data_dir = user_dir;
  callbacks.shared_data_dir = shared_dir;
  callbacks.run_exclusive = [](const auto& op) { return op(); };
  // The verification host exposes only what the real deployer transaction
  // exposes: real stages, plus optional delay/first-attempt failure so the
  // progress window and its retry path can be observed from UI automation.
  const bool slow_deploy = _wgetenv(L"ENDFIELD_TEST_SLOW_DEPLOY") != nullptr;
  const bool fail_once =
      _wgetenv(L"ENDFIELD_TEST_FAIL_DEPLOY_ONCE") != nullptr;
  int deploy_attempts = 0;
  callbacks.run_maintenance = [slow_deploy, fail_once, &deploy_attempts](
                                  const auto& op, const auto& rollback) {
    ReportDeployStage(DeployStage::Preparing);
    if (slow_deploy) Sleep(250);
    const int result = op();
    if (result) {
      rollback();
      return result;
    }
    ReportDeployStage(DeployStage::Deploying);
    if (slow_deploy) Sleep(900);
    if (fail_once && ++deploy_attempts == 1) {
      rollback();
      return 1;
    }
    ReportDeployStage(DeployStage::Resuming);
    if (slow_deploy) Sleep(300);
    return 0;
  };
  if (mode.rfind(L"--migration-", 0) == 0) {
    const auto read = [](const std::filesystem::path& path) {
      std::ifstream stream(path, std::ios::binary);
      return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    const auto original = read(user_dir / L"default.custom.yaml");
    bool applied = false;
    std::wstring status, error;
    if (!ReconcileSchemaSelection(callbacks, &applied, &status, &error)) {
      std::wcerr << error << L"\n"; return 21;
    }
    const auto saved = read(user_dir / L"default.custom.yaml");
    RimeConfig config{};
    rime->config_init(&config);
    if (!rime->config_load_string(&config, saved.c_str())) return 22;
    const auto count = rime->config_list_size(&config, "patch/schema_list");
    std::vector<std::string> selected;
    for (size_t index = 0; index < count; ++index) {
      const auto key = "patch/schema_list/@" + std::to_string(index) + "/schema";
      const char* id = rime->config_get_cstring(&config, key.c_str());
      if (id) selected.emplace_back(id);
    }
    rime->config_close(&config);
    const bool expected_applied = mode != L"--migration-valid";
    const size_t expected_count = mode == L"--migration-stale" ? 9 : 1;
    if (applied != expected_applied || selected.size() != expected_count ||
        std::find(selected.begin(), selected.end(), "luna_pinyin") != selected.end()) return 23;
    if (!expected_applied && read(user_dir / L"default.custom.yaml") != original) return 24;
    // Reconciliation saves the source before the caller compiles the workspace.
    if (read(user_dir / L"default.custom.yaml").find("menu/page_size") == std::string::npos) return 26;
    std::cout << "PASS migration applied=" << applied << " selected=" << selected.size() << "\n";
    return 0;
  }
  if (mode == L"--pagination") {
    const auto patch = user_dir / L"default.custom.yaml";
    const auto appearance = user_dir / L"endfield.appearance.yaml";
    const auto read = [&] {
      std::ifstream stream(patch, std::ios::binary);
      return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    const auto deploy_page_size = [&](int* count, std::string* alternative) {
      if (!rime->deploy()) return 1;
      RimeConfig deployed{};
      if (!rime->schema_open("rime_ice", &deployed)) return 2;
      int value = 0;
      const bool found = rime->config_get_int(&deployed, "menu/page_size", &value);
      const char* keys =
          rime->config_get_cstring(&deployed, "menu/alternative_select_keys");
      if (alternative) *alternative = keys ? keys : "";
      rime->config_close(&deployed);
      if (!found) return 3;
      *count = value;
      return 0;
    };
    // Each case starts from a clean appearance file. The value 7 is the base
    // page size shipped in default.yaml, which must be inherited again when
    // this product never replaced an existing patch.
    struct Case { int previous; bool quoted; };
    const Case cases[] = {{-1, false}, {7, false}, {7, true}};
    for (const auto& current : cases) {
      std::filesystem::remove(appearance);
      {
        std::ofstream stream(patch, std::ios::binary | std::ios::trunc);
        stream << "patch:\n  menu/alternative_select_keys: '123456789'\n";
        if (current.previous >= 0)
          stream << (current.quoted ? "  \"menu/page_size\": "
                                    : "  menu/page_size: ")
                 << current.previous << "\n";
      }
      auto p = weasel::LoadEndfieldAppearance();
      std::wstring error;
      p.candidate_count = 3;
      if (!ApplyAppearance(callbacks, p, {}, {}, &error)) { std::wcerr << L"Apply count=3 failed: " << error << L"\n"; return 31; }
      const FlatPatchPageSize written = ReadFlatPatchPageSize(read());
      if (!written.present || written.value != 3) { std::cerr << "count patch missing or wrong: " << read() << "\n"; return 36; }
      const auto owned = weasel::LoadEndfieldAppearance();
      const int captured = current.previous >= 0 ? current.previous : -1;
      if (owned.candidate_count != 3 || owned.page_size_owned != 1 ||
          owned.page_size_applied != 3 || owned.page_size_previous != captured) {
        std::cerr << "ownership bookkeeping wrong: applied=" << owned.page_size_applied
                  << " previous=" << owned.page_size_previous << "\n";
        return 37;
      }
      int count = 0;
      std::string alternative;
      int deployed = deploy_page_size(&count, &alternative);
      if (deployed == 1) return 32;
      if (deployed == 2) return 33;
      if (deployed != 0 || count != 3) { std::cerr << "deployed page size=" << count << "\n"; return 34; }
      if (alternative != "123456789") { std::cerr << "unrelated patch not deployed: " << alternative << "\n"; return 41; }
      p.candidate_count = 0;
      if (!ApplyAppearance(callbacks, p, {}, {}, &error)) { std::wcerr << L"Apply count=0 failed: " << error << L"\n"; return 35; }
      const FlatPatchPageSize restored = ReadFlatPatchPageSize(read());
      const bool patch_restored =
          current.previous < 0 ? !restored.present
                               : restored.present && restored.value == current.previous;
      if (!patch_restored || read().find("menu/alternative_select_keys") == std::string::npos) {
        std::cerr << "restore wrong: " << read() << "\n";
        return 38;
      }
      const auto after = weasel::LoadEndfieldAppearance();
      if (after.candidate_count != 0 || after.page_size_owned != 0 ||
          after.page_size_previous != -1 || after.page_size_applied != -1) {
        std::cerr << "ownership not reset: owned=" << after.page_size_owned
                  << " previous=" << after.page_size_previous
                  << " applied=" << after.page_size_applied << "\n";
        return 39;
      }
      const int expected = current.previous >= 0 ? current.previous : 7;
      deployed = deploy_page_size(&count, &alternative);
      if (deployed == 1) return 32;
      if (deployed == 2) return 33;
      if (deployed != 0 || count != expected) { std::cerr << "deployed restored page size=" << count << " expected " << expected << "\n"; return 40; }
      if (alternative != "123456789") { std::cerr << "unrelated patch lost: " << alternative << "\n"; return 41; }
      std::cout << "PASS deployed candidate page size=3, restored patch=" << current.previous
                << " -> deployed " << expected << " (quoted form=" << current.quoted << ")\n";
    }
    return 0;
  }
  if (std::wstring(argv[3]) == L"--install") {
    std::vector<std::string> selected;
    ShowEndfieldInstallPicker(nullptr, callbacks, &selected);
    return 0;
  }
  if (std::wstring(argv[3]) == L"--install-skip") {
    // Mirrors the deployer's skipped-picker path: no window exists yet, the
    // selection is reconciled, then the workspace is deployed under the same
    // progress window.
    std::wstring error;
    return RunWithDeployProgress(
        nullptr, CurrentDeployProgressTheme(), L"正在完成安装并部署输入方案",
        [&](DeployProgressSession& session) {
          session.Stage(L"正在检查方案选择", 1, 4);
          bool applied = false;
          std::wstring status;
          if (!ReconcileSchemaSelection(callbacks, &applied, &status, &error)) {
            session.Fail(error.empty() ? L"无法检查输入方案。" : error);
            return 1;
          }
          if (applied)
            return 0;
          ReportDeployStage(DeployStage::Deploying);
          if (slow_deploy) Sleep(900);
          ReportDeployStage(DeployStage::Resuming);
          if (slow_deploy) Sleep(300);
          return 0;
        });
  }
  if (std::wstring(argv[3]) == L"--import-folder" ||
      std::wstring(argv[3]) == L"--import-zip") {
    const bool package = std::wstring(argv[3]) == L"--import-zip";
    if (argc < 5) {
      std::fwprintf(
          stderr,
          L"usage: settings_preview <shared> <profile> --import-folder|--import-zip <path> [expected-schema-id]\n");
      return 2;
    }
    std::wstring status, error;
    if (!weasel::deployer::ImportRecipesAtPath(
            callbacks, std::filesystem::path(argv[4]), !package, false, &status,
            &error)) {
      std::cerr << "IMPORT-FAILED[" << error.size() << "] "
                << wstring_to_string(error, CP_UTF8) << "\n";
      return 20;
    }
    std::cout << "IMPORT-OK " << wstring_to_string(status, CP_UTF8) << "\n";
    if (!rime->deploy()) {
      std::cerr << "DEPLOY-FAILED\n";
      return 21;
    }
    std::vector<SchemaItem> schemas;
    if (!LoadSchemas(&schemas, &error)) {
      std::cerr << "SCHEMA-LIST-FAILED "
                << wstring_to_string(error, CP_UTF8) << "\n";
      return 22;
    }
    std::cout << "SCHEMAS=" << schemas.size() << "\n";
    for (const auto& schema : schemas)
      std::cout << (schema.selected ? "* " : "- ") << schema.id << "\n";
    if (argc < 6)
      return 0;
    const std::string expected = wstring_to_string(argv[5], CP_UTF8);
    bool found = false;
    for (const auto& schema : schemas)
      found = found || schema.id == expected;
    if (!found) {
      std::cerr << "EXPECTED-SCHEMA-MISSING " << expected << "\n";
      return 23;
    }
    std::cout << "EXPECTED-SCHEMA-LISTED " << expected << "\n";
    if (!ApplySchemas(callbacks, {expected}, &error)) {
      std::cerr << "SCHEMA-APPLY-FAILED "
                << wstring_to_string(error, CP_UTF8) << "\n";
      return 24;
    }
    if (!rime->deploy()) {
      std::cerr << "SCHEMA-DEPLOY-FAILED\n";
      return 25;
    }
    if (!LoadSchemas(&schemas, &error)) {
      std::cerr << "SCHEMA-LIST-FAILED "
                << wstring_to_string(error, CP_UTF8) << "\n";
      return 26;
    }
    for (const auto& schema : schemas)
      if (schema.id == expected && schema.selected) {
        std::cout << "EXPECTED-SCHEMA-SELECTED " << expected << "\n";
        return 0;
      }
    std::cerr << "EXPECTED-SCHEMA-NOT-SELECTED " << expected << "\n";
    return 27;
  }
  if (std::wstring(argv[3]) == L"--show") {
    ShowEndfieldSettings(nullptr, callbacks, SettingsPage::Appearance);
    return 0;
  }
  std::wstring error;
  std::vector<SchemaItem> schemas;
  if (!LoadSchemas(&schemas, &error) || schemas.empty()) {
    std::wcerr << L"Schema enumeration failed " << error << L"\n";
    return 3;
  }
  std::cout << "Schemas=" << schemas.size() << "\n";
  auto p = weasel::LoadEndfieldAppearance();
  p.motion = 1;
  if (!ApplyAppearance(callbacks, p, "aqua", "aqua", &error) ||
      weasel::LoadEndfieldAppearance().motion != 1) {
    std::wcerr << L"Appearance round trip failed " << error << L"\n";
    return 4;
  }
  callbacks.run_maintenance = [](const auto& op, const auto& rollback) {
    op(); rollback(); return 1;
  };
  p.motion = 0;
  if (ApplyAppearance(callbacks, p, "aqua", "aqua", &error) ||
      weasel::LoadEndfieldAppearance().motion != 1) return 5;
  std::vector<BackupFileItem> files;
  if (!ListBackupFiles(callbacks, &files, &error) || files.empty()) return 6;
  std::filesystem::path backup;
  if (!CreateBackup(callbacks, {L"weasel.custom.yaml", L"endfield.appearance.yaml"},
                    user_dir.parent_path(), &backup, &error)) return 7;
  std::vector<BackupManifestItem> manifest;
  if (!ReadBackupManifest(backup / L"Endfield-backup.tsv", &manifest, &error) ||
      manifest.size() != 2) return 8;
  callbacks.run_maintenance = [](const auto& op, const auto& rollback) {
    const int result = op();
    if (result) rollback();
    return result;
  };
  const auto words = user_dir / L"verification-words.txt";
  std::ofstream(words) << "终末地\tzhong mo di\t2\n";
  int count = 0;
  if (!ImportDictionary(callbacks, L"endfield_verification", words, &count, &error)) {
    std::wcerr << error << L"\n"; return 9;
  }
  if (!ExportDictionary(callbacks, L"endfield_verification", user_dir / L"export.txt", &count, &error) || count < 1) return 10;
  std::wstring snapshot;
  if (!BackupDictionary(callbacks, L"endfield_verification", &snapshot, &error)) {
    std::wcerr << error << L"\n"; return 11;
  }
  if (!RestoreDictionary(callbacks, snapshot, &error)) return 12;
  std::cout << "PASS dictionary import/export and snapshot restore\n";
  const auto confirm = SetTimer(nullptr, 0, 30, [](HWND, UINT, UINT_PTR, DWORD) {
    EnumWindows([](HWND window, LPARAM) -> BOOL {
      DWORD process = 0;
      GetWindowThreadProcessId(window, &process);
      wchar_t title[128]{};
      GetWindowTextW(window, title, 128);
      if (process == GetCurrentProcessId() && std::wstring(title) == L"确认恢复")
        PostMessageW(window, WM_COMMAND, IDYES, 0);
      return TRUE;
    }, 0);
  });
  std::filesystem::remove(user_dir / L"endfield.appearance.yaml");
  std::wstring status;
  const bool restored = RestoreBackup(callbacks, nullptr, backup / L"Endfield-backup.tsv",
                                      {L"endfield.appearance.yaml"}, &status, &error);
  KillTimer(nullptr, confirm);
  if (!restored || weasel::LoadEndfieldAppearance().motion != 1) {
    std::wcerr << error << L"\n"; return 13;
  }
  callbacks.run_maintenance = [](const auto& op, const auto& rollback) {
    op(); rollback(); return 1;
  };
  if (ApplySchemas(callbacks, {"rime_ice"}, &error)) return 14;
  std::vector<SchemaItem> restored_schemas;
  if (!LoadSchemas(&restored_schemas, &error)) return 15;
  const auto selected = [](const auto& list) {
    std::vector<std::string> ids;
    for (const auto& item : list) if (item.selected) ids.push_back(item.id);
    return ids;
  };
  if (selected(restored_schemas) != selected(schemas)) return 16;
  std::cout << "PASS appearance save, failed-operation rollback, backup checksum/restore, schema rollback\n";
  return 0;
}
