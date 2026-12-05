#include "stdafx.h"
#include "ManagementCenter.h"
#include "EndfieldSettingsWindow.h"

namespace weasel::deployer {

INT_PTR ShowManagementCenter(HWND owner,
                             const ManagementCenterCallbacks& callbacks,
                             SettingsPage initial_page) {
  return ShowEndfieldSettings(owner, callbacks, initial_page);
}

}  // namespace weasel::deployer
