#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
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
  callbacks.run_maintenance = [](const auto& op, const auto& rollback) {
    const int result = op();
    if (result) rollback();
    return result;
  };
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
  if (ApplySchemas(callbacks, {"luna_pinyin"}, &error)) return 14;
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
