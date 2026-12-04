#pragma once

#include <windows.h>
#include <filesystem>
#include <functional>

namespace weasel::deployer {

// The host owns Rime initialization and maintenance/deployment sequencing.
// run_maintenance must call rollback before leaving maintenance when operation,
// deployment, or either callback throws/fails. rollback must be idempotent and
// throw if file recovery fails. The operation returns zero only on success.
struct ManagementCenterCallbacks {
  std::filesystem::path user_data_dir;
  std::filesystem::path shared_data_dir;
  std::function<int(const std::function<int()>& operation,
                    const std::function<void()>& rollback)>
      run_maintenance;
  std::function<int()> open_appearance;
  std::function<int()> open_classic_settings;
  std::function<int()> open_dictionary_manager;
};

// Opens the native, modal management center. Does not initialize or deploy
// Rime.
INT_PTR ShowManagementCenter(HWND owner,
                             const ManagementCenterCallbacks& callbacks);

}  // namespace weasel::deployer
