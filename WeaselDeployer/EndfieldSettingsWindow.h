#pragma once

#include "ManagementCenter.h"

namespace weasel::deployer {

// Native, modal settings window. The caller owns Rime initialization; every
// mutating action goes through the supplied callbacks.
INT_PTR ShowEndfieldSettings(HWND owner,
                             const ManagementCenterCallbacks& callbacks,
                             SettingsPage initial_page);

}  // namespace weasel::deployer
