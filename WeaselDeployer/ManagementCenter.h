#pragma once

#include <windows.h>
#include <filesystem>
#include <functional>
#include <string>

namespace weasel::deployer {

enum class SettingsPage {
  Appearance = 0,
  Schemas,
  Dictionary,
  Backup,
  Advanced,
  Personalization,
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
  // Moves the Rime user data directory to |destination|. The callback quiesces
  // the input service itself, copies the profile without overwriting, writes
  // the registry switch, and returns 0 only after the destination is committed.
  // The caller must close the settings window immediately on success: the
  // in-process Rime instance and this callback table still refer to the old
  // directory. The host completes reinitialization and deployment after the
  // window closes and rolls the registry back if that fails. On failure the
  // callback returns nonzero, sets |error|, and leaves the old directory active.
  std::function<int(const std::filesystem::path& destination,
                    std::wstring* status,
                    std::wstring* error)>
      change_data_directory;
};

// Opens the native, modal management center. Does not initialize or deploy
// Rime.
INT_PTR ShowManagementCenter(HWND owner,
                             const ManagementCenterCallbacks& callbacks,
                             SettingsPage initial_page = SettingsPage::Appearance);

}  // namespace weasel::deployer
