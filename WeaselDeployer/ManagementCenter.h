#pragma once

#include <windows.h>
#include <filesystem>
#include <functional>

namespace weasel::deployer {

enum class SettingsPage {
  Appearance = 0,
  Schemas,
  Dictionary,
  Backup,
  Advanced,
};

// The host owns Rime initialization and maintenance/deployment sequencing.
// run_maintenance must call rollback before leaving maintenance when operation,
// deployment, or either callback throws/fails. rollback must be idempotent and
// throw if file recovery fails. The operation returns zero only on success.
// run_exclusive runs one short action under the deployer marker and input
// service maintenance without a workspace deployment.
struct ManagementCenterCallbacks {
  std::filesystem::path user_data_dir;
  std::filesystem::path shared_data_dir;
  std::function<int(const std::function<int()>& operation,
                    const std::function<void()>& rollback)>
      run_maintenance;
  std::function<int(const std::function<int()>& operation)> run_exclusive;
  std::function<int()> open_classic_settings;
};

// Opens the native, modal management center. Does not initialize or deploy
// Rime.
INT_PTR ShowManagementCenter(HWND owner,
                             const ManagementCenterCallbacks& callbacks,
                             SettingsPage initial_page = SettingsPage::Appearance);

}  // namespace weasel::deployer
