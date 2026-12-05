#pragma once

#include "ManagementCenter.h"

#include <string>
#include <vector>

namespace weasel::deployer {

// Native, modal settings window. The caller owns Rime initialization; every
// mutating action goes through the supplied callbacks.
INT_PTR ShowEndfieldSettings(HWND owner,
                             const ManagementCenterCallbacks& callbacks,
                             SettingsPage initial_page);

// Native, modal installation picker: input scheme selection only. No
// navigation, no appearance editing, no classic preference dialogs. Returns
// IDOK when the checked schemes were applied and the workspace deployed.
// IDCANCEL means the user skipped the selection; installation must continue
// with the existing (or bundled default) schemes. |selected| receives the
// applied scheme ids, empty when nothing was applied (no scheme available).
// The caller owns Rime initialization and any remaining deployment.
INT_PTR ShowEndfieldInstallPicker(HWND owner,
                                  const ManagementCenterCallbacks& callbacks,
                                  std::vector<std::string>* selected);

}  // namespace weasel::deployer
