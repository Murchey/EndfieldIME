#pragma once

#include <string>
#include <vector>
#include "ManagementCenter.h"

class UIStyleSettings;

class Configurator {
 public:
  explicit Configurator();

  void Initialize();
  int Run(bool installing);
  int Manage(weasel::deployer::SettingsPage page =
                 weasel::deployer::SettingsPage::Appearance);
  int Appearance();
  int UpdateWorkspace(bool report_errors = false);
  int DictManagement();
  int DictManagement(const std::vector<std::wstring>& args);
  int SyncUserData();
};
