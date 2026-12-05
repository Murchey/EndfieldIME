#pragma once

#include <string>
#include <vector>
#include "ManagementCenter.h"

class UIStyleSettings;

class Configurator {
 public:
  explicit Configurator();

  void Initialize();
  // Interactive installation shows the scheme picker only; silent installation
  // skips every window and just reconciles the schema selection and deploys.
  int Run(bool installing, bool silent = false);
  int Manage(weasel::deployer::SettingsPage page =
                 weasel::deployer::SettingsPage::Appearance);
  int Appearance();
  int UpdateWorkspace(bool report_errors = false, bool show_dialogs = true);
  int DictManagement();
  int DictManagement(const std::vector<std::wstring>& args);
  int SyncUserData();

 private:
  weasel::deployer::ManagementCenterCallbacks MakeCallbacks(bool quiet);
};
