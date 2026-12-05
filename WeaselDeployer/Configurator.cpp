#include "stdafx.h"
#include "WeaselDeployer.h"
#include "Configurator.h"
#include "SwitcherSettingsDialog.h"
#include "UIStyleSettings.h"
#include "UIStyleSettingsDialog.h"
#include "DictManagementDialog.h"
#include "EndfieldSettingsWindow.h"
#include "ManagementCenter.h"
#include "ManagementService.h"
#include <EndfieldUserData.h>
#include <WeaselConstants.h>
#include <WeaselIPC.h>
#include <WeaselIPCData.h>
#include <WeaselUtility.h>
#pragma warning(disable : 4005)
#include <rime_api.h>
#include <rime_levers_api.h>
#pragma warning(default : 4005)
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include "WeaselDeployer.h"

namespace {

constexpr int kDictCliUsageError = 2;

bool IsDictCommand(const std::wstring& value, const wchar_t* command) {
  return _wcsicmp(value.c_str(), command) == 0;
}

RimeLeversApi* GetLeversApi() {
  RimeModule* levers = rime_get_api()->find_module("levers");
  if (!levers)
    return nullptr;
  return (RimeLeversApi*)levers->get_api();
}

void PrintDictCliUsage() {
  std::wcerr << L"Usage: WeaselDeployer.exe /dict <command> [arguments]\n"
             << L"Commands:\n"
             << L"  list\n"
             << L"  backup <dict-name>\n"
             << L"  restore <snapshot-file>\n"
             << L"  export <dict-name> <text-file>\n"
             << L"  import <dict-name> <text-file>\n";
}

std::filesystem::path UserDataSyncDir(RimeApi* rime) {
  char dir[MAX_PATH] = {0};
  rime->get_user_data_sync_dir(dir, _countof(dir));
  return std::filesystem::path(u8tow(dir));
}

}  // namespace

static void CreateFileIfNotExist(std::string filename) {
  std::filesystem::path file_path = WeaselUserDataPath() / u8tow(filename);
  DWORD dwAttrib = GetFileAttributes(file_path.c_str());
  if (!(INVALID_FILE_ATTRIBUTES != dwAttrib &&
        0 == (dwAttrib & FILE_ATTRIBUTE_DIRECTORY))) {
    std::wofstream o(file_path.c_str(), std::ios::app);
    o.close();
  }
}
Configurator::Configurator() {
  std::error_code error;
  std::filesystem::create_directories(WeaselUserDataPath(), error);
  CreateFileIfNotExist("default.custom.yaml");
  CreateFileIfNotExist("weasel.custom.yaml");
}

void Configurator::Initialize() {
  RIME_STRUCT(RimeTraits, weasel_traits);
  std::string shared_dir = wtou8(WeaselSharedDataPath().wstring());
  std::string user_dir = wtou8(WeaselUserDataPath().wstring());
  weasel_traits.shared_data_dir = shared_dir.c_str();
  weasel_traits.user_data_dir = user_dir.c_str();
  weasel_traits.prebuilt_data_dir = weasel_traits.shared_data_dir;
  weasel_traits.distribution_name = WEASEL_DISTRIBUTION_NAME;
  weasel_traits.distribution_code_name = WEASEL_CODE_NAME;
  weasel_traits.distribution_version = WEASEL_PRODUCT_VERSION;
  weasel_traits.app_name = WEASEL_RIME_APP_NAME;
  std::string log_dir = WeaselLogPath().u8string();
  weasel_traits.log_dir = log_dir.c_str();
  RimeApi* rime_api = rime_get_api();
  assert(rime_api);
  rime_api->setup(&weasel_traits);
  LOG(INFO) << "WeaselDeployer reporting.";
  rime_api->deployer_initialize(NULL);
}

static bool configure_switcher(RimeLeversApi* api,
                               RimeSwitcherSettings* switchcer_settings,
                               bool* reconfigured) {
  RimeCustomSettings* settings = (RimeCustomSettings*)switchcer_settings;
  if (!api->load_settings(settings))
    return false;
  SwitcherSettingsDialog dialog(switchcer_settings);
  if (dialog.DoModal() == IDOK) {
    if (api->save_settings(settings))
      *reconfigured = true;
    return true;
  }
  return false;
}

static bool configure_ui(RimeLeversApi* api,
                         UIStyleSettings* ui_style_settings,
                         bool* reconfigured) {
  RimeCustomSettings* settings = ui_style_settings->settings();
  if (!api->load_settings(settings))
    return false;
  UIStyleSettingsDialog dialog(ui_style_settings);
  if (dialog.DoModal() == IDOK) {
    if (api->save_settings(settings))
      *reconfigured = true;
    return true;
  }
  return false;
}

int Configurator::Run(bool installing, bool silent) {
  if (installing) {
    weasel::deployer::ManagementCenterCallbacks callbacks =
        MakeCallbacks(silent);

    if (silent) {
      // A silent installation must never open a window. Migrate any stale
      // schema ids so the switcher keeps working after an upgrade, then deploy.
      bool applied = false;
      std::wstring status;
      std::wstring error;
      if (!weasel::deployer::ReconcileSchemaSelection(callbacks, &applied,
                                                      &status, &error)) {
        // A silent install must not hide a failed schema migration behind a
        // successful deploy: the switcher would still list retired schemes.
        LOG(ERROR) << "Could not reconcile schema selection: "
                   << wtou8(error);
        return 1;
      }
      if (applied)
        LOG(INFO) << "Migrated schema selection: " << wtou8(status);
      return applied ? 0 : UpdateWorkspace(false, false);
    }

    std::vector<std::string> selected;
    const INT_PTR picked =
        weasel::deployer::ShowEndfieldInstallPicker(nullptr, callbacks,
                                                    &selected);
    if (picked == IDOK && !selected.empty())
      return 0;
    if (picked == IDOK) {
      // The picker accepted the installation without a usable schema (nothing
      // was available to select). This deployment still gets the progress
      // window, so the installer does not look stuck while Rime compiles.
      const int deployed = weasel::deployer::RunWithDeployProgress(
          nullptr, weasel::deployer::CurrentDeployProgressTheme(),
          L"正在完成安装并部署输入方案",
          [&](weasel::deployer::DeployProgressSession& session) {
            if (UpdateWorkspace(false, false) != 0) {
              session.Fail(L"部署未完成，输入服务可能尚未恢复。");
              return 1;
            }
            return 0;
          });
      if (deployed != 0)
        MessageBoxW(nullptr,
                    L"安装已写入文件，但部署未完成；请从托盘菜单重新部署。",
                    WEASEL_PRODUCT_NAME, MB_OK | MB_ICONWARNING);
      return deployed;
    }

    // The picker was skipped or could not open. Keep a resolvable selection,
    // migrate stale ids, and deploy anyway: the installer has already copied
    // files, so completing the installation is safer than leaving it half done.
    // The same progress window covers this deployment, so a skipped selection
    // does not look like a hung installer.
    std::wstring error;
    const int deployed = weasel::deployer::RunWithDeployProgress(
        nullptr, weasel::deployer::CurrentDeployProgressTheme(),
        L"正在完成安装并部署输入方案",
        [&](weasel::deployer::DeployProgressSession& session) {
          bool applied = false;
          std::wstring status;
          if (!weasel::deployer::ReconcileSchemaSelection(callbacks, &applied,
                                                          &status, &error)) {
            session.Fail(error.empty() ? L"无法检查输入方案。" : error);
            return 1;
          }
          if (applied)
            return 0;
          if (UpdateWorkspace(false, false) != 0) {
            session.Fail(L"部署未完成，输入服务可能尚未恢复。");
            return 1;
          }
          return 0;
        });
    if (deployed != 0) {
      MessageBoxW(nullptr,
                  error.empty()
                      ? L"安装已写入文件，但部署未完成；请从托盘菜单重新部署。"
                      : error.c_str(),
                  WEASEL_PRODUCT_NAME, MB_OK | MB_ICONWARNING);
      return 1;
    }
    return 0;
  }

  RimeModule* levers = rime_get_api()->find_module("levers");
  if (!levers)
    return 1;
  RimeLeversApi* api = (RimeLeversApi*)levers->get_api();
  if (!api)
    return 1;

  bool reconfigured = false;

  RimeSwitcherSettings* switcher_settings = api->switcher_settings_init();
  UIStyleSettings ui_style_settings;

  // Classic entry point: the old scheme and style dialogs stay available from
  // the advanced settings page, but the installer never shows them.
  configure_switcher(api, switcher_settings, &reconfigured) &&
      configure_ui(api, &ui_style_settings, &reconfigured);

  api->custom_settings_destroy((RimeCustomSettings*)switcher_settings);

  if (reconfigured) {
    return UpdateWorkspace(true);
  }
  return 0;
}

namespace {
// Exclude the input service from Rime mutations, then release the marker before
// asking it to reinitialize. The deployer process holds its own outer mutex.
class MaintenanceScope {
 public:
  MaintenanceScope() {
    marker_ = CreateMutexW(nullptr, TRUE, WEASEL_DEPLOYER_MUTEX);
    if (!marker_ || GetLastError() == ERROR_ALREADY_EXISTS) {
      if (marker_)
        CloseHandle(marker_);
      marker_ = nullptr;
      return;
    }
    const bool server_present =
        FindWindowW(WEASEL_IPC_WINDOW, nullptr) != nullptr;
    connected_ = client_.Connect();
    if (connected_)
      ready_ = client_.StartMaintenance();
    else
      ready_ = !server_present;
  }
  ~MaintenanceScope() { Finish(); }
  bool ready() const { return ready_; }
  bool Finish() {
    if (!marker_)
      return true;
    CloseHandle(marker_);
    marker_ = nullptr;
    if (!connected_)
      return true;
    return (client_.Connect() && client_.EndMaintenance());
  }

 private:
  weasel::Client client_;
  HANDLE marker_ = nullptr;
  bool connected_ = false;
  bool ready_ = false;
};

struct PendingUserDataMove {
  weasel::userdata::MovePlan plan;
  fs::path previous_dir;
  std::wstring previous_registry_value;
  bool previous_registry_present = false;
  std::unique_ptr<MaintenanceScope> maintenance;
};

bool ReadRegisteredUserDir(std::wstring* value,
                           bool* present,
                           std::wstring* error) {
  *present = false;
  value->clear();
  WCHAR buffer[32767] = {0};
  DWORD size = sizeof(buffer);
  DWORD type = 0;
  const LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                                      L"RimeUserDir", RRF_RT_REG_SZ, &type,
                                      buffer, &size);
  if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND)
    return true;
  if (status == ERROR_SUCCESS) {
    if (type != REG_SZ) {
      if (error)
        *error = L"当前 RimeUserDir 不是字符串值，未修改。";
      return false;
    }
    if (buffer[0] != L'\0') {
      *value = buffer;
      *present = true;
    }
    return true;
  }
  if (error)
    *error = L"无法读取当前 RimeUserDir：\n" +
             weasel::userdata::FormatWin32Error(status);
  return false;
}

bool SetRegisteredUserDirValue(const std::wstring& value,
                                     std::wstring* error) {
  HKEY key = nullptr;
  LSTATUS status =
      RegCreateKeyExW(HKEY_CURRENT_USER, WEASEL_REG_KEY, 0, nullptr, 0,
                      KEY_SET_VALUE, nullptr, &key, nullptr);
  if (status != ERROR_SUCCESS) {
    if (error)
      *error = L"无法打开 EndfieldIME 注册表项：\n" +
               weasel::userdata::FormatWin32Error(status);
    return false;
  }
  status = RegSetValueExW(key, L"RimeUserDir", 0, REG_SZ,
                          reinterpret_cast<const BYTE*>(value.c_str()),
                          static_cast<DWORD>((value.size() + 1) *
                                             sizeof(wchar_t)));
  RegCloseKey(key);
  if (status != ERROR_SUCCESS) {
    if (error)
      *error = L"无法写入 RimeUserDir：\n" +
               weasel::userdata::FormatWin32Error(status);
    return false;
  }
  return true;
}

bool SetRegisteredUserDir(const fs::path& directory, std::wstring* error) {
  return SetRegisteredUserDirValue(directory.wstring(), error);
}

bool DeleteRegisteredUserDir(std::wstring* error) {
  const LSTATUS status =
      RegDeleteKeyValueW(HKEY_CURRENT_USER, WEASEL_REG_KEY, L"RimeUserDir");
  if (status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND ||
      status == ERROR_PATH_NOT_FOUND)
    return true;
  if (error)
    *error = L"无法恢复 RimeUserDir 注册表值：\n" +
             weasel::userdata::FormatWin32Error(status);
  return false;
}

std::wstring UserDataMoveStatus(const weasel::userdata::MovePlan& plan,
                                const fs::path& previous_dir) {
  return weasel::userdata::MovePlanSummary(plan) +
         L"\n新位置：" + plan.destination.wstring() +
         L"\n原位置保留：" + previous_dir.wstring();
}

// Starts a move transaction. The input service stays in maintenance mode until
// the caller closes the settings window and finishes the deployment, because
// the settings window and this process still hold Rime objects created with the
// old directory.
int BeginUserDataMove(const fs::path& source,
                      const fs::path& destination,
                      PendingUserDataMove* pending,
                      bool* active,
                      std::wstring* status,
                      std::wstring* error) {
  if (active && *active) {
    if (error)
      *error = L"用户目录迁移已在进行，请先关闭设置窗口。";
    return 1;
  }
  *active = false;
  if (error)
    error->clear();
  if (status)
    status->clear();
  if (!pending || source.empty() || destination.empty()) {
    if (error)
      *error = L"用户目录迁移参数为空。";
    return 1;
  }

  weasel::userdata::MovePlan plan;
  std::wstring plan_error;
  if (!weasel::userdata::BuildMovePlan(source, destination, &plan,
                                       &plan_error)) {
    if (error)
      *error = plan_error;
    return 1;
  }

  std::wstring previous_value;
  bool previous_present = false;
  std::wstring registry_error;
  if (!ReadRegisteredUserDir(&previous_value, &previous_present,
                             &registry_error)) {
    if (error)
      *error = registry_error;
    return 1;
  }

  auto maintenance = std::make_unique<MaintenanceScope>();
  if (!maintenance->ready()) {
    if (error)
      *error = L"输入服务正忙，未能进入维护模式；用户目录未修改。";
    return 1;
  }

  std::wstring copy_error;
  if (!weasel::userdata::ExecuteMovePlan(plan, &copy_error)) {
    const bool resumed = maintenance->Finish();
    if (error) {
      *error = copy_error;
      if (!resumed)
        *error += L"\n输入服务未确认恢复，请重新启动 EndfieldIME。";
    }
    return 1;
  }

  std::wstring write_error;
  if (!SetRegisteredUserDir(destination, &write_error)) {
    std::wstring cleanup_error;
    if (!weasel::userdata::RemoveMovePlanCopies(plan, &cleanup_error) &&
        error) {
      write_error += L"\n" + cleanup_error;
    }
    const bool resumed = maintenance->Finish();
    if (error) {
      *error = write_error;
      if (!resumed)
        *error += L"\n输入服务未确认恢复，请重新启动 EndfieldIME。";
    }
    return 1;
  }

  pending->plan = std::move(plan);
  pending->previous_dir = source;
  pending->previous_registry_value = std::move(previous_value);
  pending->previous_registry_present = previous_present;
  pending->maintenance = std::move(maintenance);
  *active = true;
  if (status)
    *status = UserDataMoveStatus(pending->plan, source);
  return 0;
}

bool DeployRimeWorkspace() {
  auto* rime = rime_get_api();
  return rime->deploy() &&
         rime->deploy_config_file("weasel.yaml", "config_version");
}

int RunManagementTransaction(const std::function<int()>& operation,
                             const std::function<void()>& rollback,
                             bool report_errors) {
  weasel::deployer::ReportDeployStage(
      weasel::deployer::DeployStage::Preparing);
  MaintenanceScope maintenance;
  if (!maintenance.ready())
    return 1;
  bool attempted_deploy = false;
  int result = 1;
  try {
    if (operation() == 0) {
      weasel::deployer::ReportDeployStage(
          weasel::deployer::DeployStage::Deploying);
      attempted_deploy = true;
      result = DeployRimeWorkspace() ? 0 : 1;
    }
  } catch (...) {
    LOG(ERROR) << "EndfieldIME configuration transaction failed.";
  }
  if (result != 0) {
    try {
      rollback();
      if (attempted_deploy && !DeployRimeWorkspace())
        LOG(ERROR) << "Could not redeploy after restoring user configuration.";
    } catch (...) {
      LOG(ERROR) << "EndfieldIME could not recover all configuration files.";
    }
  }
  weasel::deployer::ReportDeployStage(
      weasel::deployer::DeployStage::Resuming);
  const bool resumed = maintenance.Finish();
  if (!resumed && report_errors)
    MessageBoxW(nullptr, L"输入服务未确认恢复，请重新启动 EndfieldIME。",
                WEASEL_PRODUCT_NAME, MB_OK | MB_ICONWARNING);
  return resumed ? result : 1;
}
}  // namespace

weasel::deployer::ManagementCenterCallbacks Configurator::MakeCallbacks(
    bool quiet) {
  weasel::deployer::ManagementCenterCallbacks callbacks;
  callbacks.user_data_dir = WeaselUserDataPath();
  callbacks.shared_data_dir = WeaselSharedDataPath();
  callbacks.run_maintenance = [quiet](
                                  const std::function<int()>& operation,
                                  const std::function<void()>& rollback) {
    return RunManagementTransaction(operation, rollback, !quiet);
  };
  callbacks.run_exclusive = [](const std::function<int()>& operation) {
    MaintenanceScope maintenance;
    if (!maintenance.ready())
      return 1;
    const int result = operation();
    if (!maintenance.Finish())
      return 1;
    return result;
  };
  callbacks.open_classic_settings = [this] { return Run(false); };
  return callbacks;
}

int Configurator::Manage(weasel::deployer::SettingsPage page) {
  weasel::deployer::ManagementCenterCallbacks callbacks = MakeCallbacks(false);
  PendingUserDataMove pending;
  bool moving_user_data = false;
  callbacks.change_data_directory = [&](const fs::path& destination,
                                        std::wstring* status,
                                        std::wstring* error) {
    return BeginUserDataMove(callbacks.user_data_dir, destination, &pending,
                             &moving_user_data, status, error);
  };

  const INT_PTR shown =
      weasel::deployer::ShowEndfieldSettings(nullptr, callbacks, page);
  if (!moving_user_data)
    return shown == -1 ? 1 : 0;

  // The settings window is closed, so the old Rime objects and the callback
  // table are no longer reachable. Reinitialize this process with the new
  // registry value, deploy, and only then let the input service resume.
  auto* rime = rime_get_api();
  rime->finalize();
  Initialize();
  const bool deployed = DeployRimeWorkspace();

  std::wstring rollback_error;
  bool restored = false;
  bool old_redeployed = false;
  if (!deployed) {
    restored =
        pending.previous_registry_present
            ? SetRegisteredUserDirValue(pending.previous_registry_value,
                                        &rollback_error)
            : DeleteRegisteredUserDir(&rollback_error);
    if (restored) {
      rime->finalize();
      Initialize();
      old_redeployed = DeployRimeWorkspace();
      std::wstring cleanup_error;
      if (!weasel::userdata::RemoveMovePlanCopies(pending.plan, &cleanup_error))
        rollback_error = cleanup_error;
    }
  }

  const bool resumed = pending.maintenance->Finish();
  if (!deployed || !resumed) {
    std::wstring message =
        L"用户目录已迁移到：\n" + pending.plan.destination.wstring() +
        L"\n\n但重新部署或恢复输入服务失败。";
    if (restored) {
      message += L"\n已恢复到原目录：\n" + pending.previous_dir.wstring();
    } else if (!deployed) {
      message +=
          L"\n未能恢复原目录注册表值；原目录内容仍保留：\n" +
          pending.previous_dir.wstring() + L"\n" +
          (rollback_error.empty() ? std::wstring() : rollback_error);
    }
    if (restored && !rollback_error.empty())
      message += L"\n" + rollback_error;
    if (deployed && !resumed)
      message += L"\n新建目录的配置已复制，请重新启动 EndfieldIME 后重试。";
    if (!old_redeployed && restored && !deployed)
      message += L"\n原目录的重新部署也未完成。";
    MessageBoxW(nullptr, message.c_str(), WEASEL_PRODUCT_NAME,
                MB_OK | MB_ICONERROR);
    return 1;
  }
  return 0;
}

int Configurator::Appearance() {
  return Manage(weasel::deployer::SettingsPage::Appearance);
}

int Configurator::UpdateWorkspace(bool report_errors, bool show_dialogs) {
  HANDLE hMutex = CreateMutex(NULL, TRUE, WEASEL_DEPLOYER_MUTEX);
  if (!hMutex) {
    LOG(ERROR) << "Error creating EndfieldIMEDeployerMutex.";
    return 1;
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    LOG(WARNING) << "another deployer process is running; aborting operation.";
    CloseHandle(hMutex);
    if (report_errors) {
      // MessageBox(NULL,
      // L"正在執行另一項部署任務，方纔所做的修改將在輸入法再次啓動後生效。",
      // L"【小狼毫】", MB_OK | MB_ICONINFORMATION);
      MSG_BY_IDS(IDS_STR_DEPLOYING_RESTARTREQ, IDS_STR_WEASEL,
                 MB_OK | MB_ICONINFORMATION);
    }
    return 1;
  }

  weasel::deployer::ReportDeployStage(
      weasel::deployer::DeployStage::Preparing);
  weasel::Client client;
  if (client.Connect()) {
    LOG(INFO) << "Turning WeaselServer into maintenance mode.";
    client.StartMaintenance();
  }

  weasel::deployer::ReportDeployStage(
      weasel::deployer::DeployStage::Deploying);
  const bool deployed = DeployRimeWorkspace();

  weasel::deployer::ReportDeployStage(
      weasel::deployer::DeployStage::Resuming);
  CloseHandle(hMutex);  // release the marker before EndMaintenance.
  const bool resumed = !client.Connect() || client.EndMaintenance();
  if (!resumed && show_dialogs)
    MessageBoxW(nullptr, L"输入服务未确认恢复，请重新启动 EndfieldIME。",
                WEASEL_PRODUCT_NAME, MB_OK | MB_ICONWARNING);
  return deployed && resumed ? 0 : 1;
}

int Configurator::DictManagement() {
  return Manage(weasel::deployer::SettingsPage::Dictionary);
}

int Configurator::DictManagement(const std::vector<std::wstring>& args) {
  if (args.empty()) {
    return DictManagement();
  }

  const std::wstring& command = args.front();
  if (IsDictCommand(command, L"help")) {
    PrintDictCliUsage();
    return args.size() == 1 ? 0 : kDictCliUsageError;
  }

  const bool list = IsDictCommand(command, L"list");
  const bool backup = IsDictCommand(command, L"backup");
  const bool restore = IsDictCommand(command, L"restore");
  const bool export_dict = IsDictCommand(command, L"export");
  const bool import_dict = IsDictCommand(command, L"import");

  const size_t expected_args =
      list ? 1 : (backup || restore ? 2 : (export_dict || import_dict ? 3 : 0));
  if (!expected_args || args.size() != expected_args) {
    PrintDictCliUsage();
    return kDictCliUsageError;
  }

  HANDLE hMutex = CreateMutex(NULL, TRUE, WEASEL_DEPLOYER_MUTEX);
  if (!hMutex) {
    LOG(ERROR) << "Error creating EndfieldIMEDeployerMutex.";
    return 1;
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    LOG(WARNING) << "another deployer process is running; aborting operation.";
    CloseHandle(hMutex);
    return 1;
  }

  weasel::Client client;
  if (client.Connect()) {
    LOG(INFO) << "Turning WeaselServer into maintenance mode.";
    client.StartMaintenance();
  }

  RimeApi* rime = rime_get_api();
  RimeLeversApi* api = GetLeversApi();
  int result = 0;

  if (!api) {
    LOG(ERROR) << "Rime levers module is unavailable.";
    result = 1;
  } else if (RIME_API_AVAILABLE(rime, run_task)) {
    rime->run_task("installation_update");
  }

  if (!result && list) {
    RimeUserDictIterator iter = {0};
    if (!api->user_dict_iterator_init(&iter)) {
      LOG(ERROR) << "Failed to enumerate user dictionaries.";
      result = 1;
    } else {
      while (const char* dict = api->next_user_dict(&iter)) {
        std::wcout << u8tow(dict) << std::endl;
      }
      api->user_dict_iterator_destroy(&iter);
    }
  } else if (!result && backup) {
    const std::string dict_name = wtou8(args[1]);
    if (!api->backup_user_dict(dict_name.c_str())) {
      LOG(ERROR) << "Failed to backup user dictionary: " << dict_name;
      result = 1;
    } else {
      const std::filesystem::path snapshot =
          UserDataSyncDir(rime) / (args[1] + L".userdb.txt");
      std::wcout << snapshot.wstring() << std::endl;
    }
  } else if (!result && restore) {
    const std::string snapshot = wtou8(args[1]);
    if (!api->restore_user_dict(snapshot.c_str())) {
      LOG(ERROR) << "Failed to restore user dictionary: " << snapshot;
      result = 1;
    }
  } else if (!result && export_dict) {
    const std::string dict_name = wtou8(args[1]);
    const std::string text_file = wtou8(args[2]);
    const int count =
        api->export_user_dict(dict_name.c_str(), text_file.c_str());
    if (count < 0) {
      LOG(ERROR) << "Failed to export user dictionary: " << dict_name;
      result = 1;
    } else {
      std::wcout << count << std::endl;
    }
  } else if (!result && import_dict) {
    const std::string dict_name = wtou8(args[1]);
    const std::string text_file = wtou8(args[2]);
    const int count =
        api->import_user_dict(dict_name.c_str(), text_file.c_str());
    if (count < 0) {
      LOG(ERROR) << "Failed to import user dictionary: " << dict_name;
      result = 1;
    } else {
      std::wcout << count << std::endl;
    }
  }

  CloseHandle(hMutex);  // should be closed before resuming service.

  if (client.Connect()) {
    LOG(INFO) << "Resuming service.";
    client.EndMaintenance();
  }
  return result;
}

int Configurator::SyncUserData() {
  MaintenanceScope maintenance;
  if (!maintenance.ready()) {
    MSG_BY_IDS(IDS_STR_DEPLOYING_WAIT, IDS_STR_WEASEL,
               MB_OK | MB_ICONINFORMATION);
    return 1;
  }
  auto* rime = rime_get_api();
  const bool syncing = rime->sync_user_data();
  if (syncing)
    rime->join_maintenance_thread();
  else
    LOG(ERROR) << "Could not sync EndfieldIME user data.";
  const bool resumed = maintenance.Finish();
  return syncing && resumed ? 0 : 1;
}
