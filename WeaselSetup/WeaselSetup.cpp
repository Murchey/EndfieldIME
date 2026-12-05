// WeaselSetup.cpp : main source file for WeaselSetup.exe
//

#include "stdafx.h"

#include "resource.h"
#include "WeaselUtility.h"
#include <EndfieldUserData.h>
#include <thread>

#include "InstallOptionsDlg.h"

#include <ShellScalingApi.h>
#include <ShlObj.h>
#include <filesystem>
#include <string>
#include <vector>
#pragma comment(lib, "Shcore.lib")
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")
CAppModule _Module;

namespace {

// WeaselUtility.h already provides the global `fs` alias for std::filesystem.

const wchar_t* SetupText(const wchar_t* hans,
                         const wchar_t* hant,
                         const wchar_t* english) {
  const LANGID lang = get_language_id();
  if (PRIMARYLANGID(lang) != LANG_CHINESE)
    return english;
  const WORD sub = SUBLANGID(lang);
  if (sub == SUBLANG_CHINESE_TRADITIONAL || sub == SUBLANG_CHINESE_HONGKONG ||
      sub == SUBLANG_CHINESE_MACAU)
    return hant;
  return hans;
}

void ReportSetupError(bool allow_ui, const std::wstring& message) {
  OutputDebugStringW((message + L"\n").c_str());
  if (allow_ui) {
    MessageBoxW(nullptr, message.c_str(), L"EndfieldIME Setup",
                MB_ICONERROR | MB_OK);
  }
}

std::wstring RegisteredUserDir() {
  WCHAR value[32767] = {0};
  DWORD size = sizeof(value);
  DWORD type = 0;
  const LSTATUS status =
      RegGetValueW(HKEY_CURRENT_USER, WEASEL_REG_KEY, L"RimeUserDir",
                   RRF_RT_REG_SZ, &type, value, &size);
  if (status == ERROR_SUCCESS && type == REG_SZ && value[0] != L'\0')
    return value;
  return {};
}

bool PickUserDirectory(fs::path* result, std::wstring* error) {
  CShellFileOpenDialog dialog(
      nullptr, FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_PICKFOLDERS);
  if (!dialog.GetPtr()) {
    if (error)
      *error = SetupText(L"无法打开文件夹选择器。", L"無法開啟資料夾選擇器。",
                         L"Could not open the folder picker.");
    return false;
  }
  dialog.GetPtr()->SetTitle(SetupText(L"选择 EndfieldIME 用户文件夹",
                                      L"選擇 EndfieldIME 使用者資料夾",
                                      L"Choose the EndfieldIME user folder"));
  if (dialog.DoModal(nullptr) != IDOK) {
    if (error)
      *error = SetupText(L"已取消选择用户文件夹。", L"已取消選擇使用者資料夾。",
                         L"User folder selection was cancelled.");
    return false;
  }
  CComPtr<IShellItem> item;
  if (FAILED(dialog.GetPtr()->GetResult(&item)) || !item) {
    if (error)
      *error = SetupText(L"无法读取所选文件夹。", L"無法讀取所選資料夾。",
                         L"Could not read the selected folder.");
    return false;
  }
  LPWSTR path = nullptr;
  if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path) {
    if (error)
      *error = SetupText(L"所选文件夹不是本地文件系统路径。",
                         L"所選資料夾不是本機檔案系統路徑。",
                         L"The selected folder is not a local filesystem path.");
    return false;
  }
  *result = fs::path(path);
  CoTaskMemFree(path);
  return true;
}

bool CheckUserDirectory(const fs::path& directory,
                        bool user_picked,
                        fs::path* result,
                        std::wstring* error) {
  weasel::userdata::EnsureDirectoryOptions options;
  options.allow_existing = true;
  options.allow_non_empty = true;
  // Known folders may be redirected through a junction; a hand-picked folder
  // must itself be a plain directory.
  options.allow_reparse = !user_picked;
  const auto checked =
      weasel::userdata::EnsureWritableDirectory(directory, options);
  if (!checked.ok) {
    if (error)
      *error = checked.error;
    return false;
  }
  if (result)
    *result = checked.path;
  return true;
}

bool OfferFallbackUserDirectory(const std::wstring& reason,
                                fs::path* result,
                                std::wstring* error) {
  const std::wstring message =
      std::wstring(SetupText(
          L"无法使用 EndfieldIME 用户目录。\n\n",
          L"無法使用 EndfieldIME 使用者目錄。\n\n",
          L"The EndfieldIME user folder cannot be used.\n\n")) +
      reason + L"\n\n" +
      SetupText(L"是：改用 AppData 默认位置\n否：选择其他文件夹\n取消：停止安装",
                L"是：改用 AppData 預設位置\n否：選擇其他資料夾\n取消：停止安裝",
                L"Yes: use the AppData default\nNo: choose another folder\n"
                L"Cancel: stop installation");
  const int choice = MessageBoxW(nullptr, message.c_str(), L"EndfieldIME Setup",
                                 MB_YESNOCANCEL | MB_ICONWARNING |
                                     MB_DEFBUTTON1);
  if (choice == IDCANCEL || choice == 0) {
    if (error)
      *error = SetupText(L"未选择可用的用户目录，安装已停止。",
                         L"未選擇可用的使用者目錄，安裝已停止。",
                         L"No usable user folder was chosen; setup stopped.");
    return false;
  }

  if (choice == IDYES) {
    std::wstring appdata_error;
    fs::path appdata = weasel::userdata::DefaultAppDataUserDirectory(&appdata_error);
    if (appdata.empty() ||
        !CheckUserDirectory(appdata, false, result, error)) {
      if (error && error->empty())
        *error = appdata_error;
      return false;
    }
    return true;
  }

  for (int attempt = 0; attempt < 2; ++attempt) {
    fs::path picked;
    std::wstring pick_error;
    if (!PickUserDirectory(&picked, &pick_error)) {
      if (error)
        *error = pick_error;
      return false;
    }
    if (CheckUserDirectory(picked, true, result, error))
      return true;
    const std::wstring message =
        (error ? *error : std::wstring()) + L"\n\n" +
        SetupText(L"请选择另一个可写文件夹。", L"請選擇另一個可寫入資料夾。",
                  L"Choose another writable folder.");
    if (MessageBoxW(nullptr, message.c_str(), L"EndfieldIME Setup",
                    MB_RETRYCANCEL | MB_ICONWARNING | MB_DEFBUTTON1) != IDRETRY)
      return false;
  }
  return false;
}

bool ResolveFirstInstallUserDirectory(bool allow_ui,
                                      fs::path* result,
                                      std::wstring* error) {
  std::wstring documents_error;
  const fs::path documents =
      weasel::userdata::DefaultDocumentsUserDirectory(&documents_error);
  if (!documents.empty()) {
    std::wstring check_error;
    if (CheckUserDirectory(documents, false, result, &check_error))
      return true;
    if (check_error.size() > documents_error.size())
      documents_error = check_error;
  } else if (documents_error.empty()) {
    documents_error = SetupText(L"无法解析文档文件夹。",
                                L"無法解析文件資料夾。",
                                L"Could not resolve the Documents folder.");
  }

  if (allow_ui)
    return OfferFallbackUserDirectory(documents_error, result, error);

  std::wstring appdata_error;
  const fs::path appdata =
      weasel::userdata::DefaultAppDataUserDirectory(&appdata_error);
  if (!appdata.empty() &&
      CheckUserDirectory(appdata, false, result, error)) {
    OutputDebugStringW(
        L"EndfieldIME Setup: using the AppData fallback user folder.\n");
    return true;
  }
  if (error) {
    *error = SetupText(
                 L"文档文件夹和 AppData 默认位置都不可用：\n",
                 L"文件資料夾和 AppData 預設位置都無法使用：\n",
                 L"Neither the Documents folder nor the AppData default is "
                 L"usable:\n") +
             documents_error;
    if (!appdata_error.empty())
      *error += L"\n" + appdata_error;
    if (error->empty())
      *error = documents_error;
  }
  return false;
}

bool SelectExistingUserDirectory(const fs::path& directory,
                                 bool allow_ui,
                                 fs::path* result,
                                 std::wstring* error) {
  std::wstring check_error;
  if (CheckUserDirectory(directory, false, result, &check_error))
    return true;
  if (allow_ui)
    return OfferFallbackUserDirectory(check_error, result, error);
  if (error)
    *error = check_error;
  return false;
}

bool WriteUserDirectory(const std::wstring& directory) {
  const LSTATUS status = SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                                        L"RimeUserDir", directory.c_str(),
                                        REG_SZ, false);
  return status == ERROR_SUCCESS;
}

std::vector<std::wstring> SplitCommandLine(const std::wstring& command) {
  std::vector<std::wstring> tokens;
  size_t i = 0;
  while (i < command.size()) {
    while (i < command.size() &&
           (command[i] == L' ' || command[i] == L'\t'))
      ++i;
    if (i >= command.size())
      break;
    std::wstring token;
    bool quoted = false;
    while (i < command.size()) {
      const wchar_t ch = command[i];
      if (ch == L'"') {
        quoted = !quoted;
        ++i;
        continue;
      }
      if (!quoted && (ch == L' ' || ch == L'\t'))
        break;
      token.push_back(ch);
      ++i;
    }
    if (!token.empty())
      tokens.push_back(std::move(token));
  }
  return tokens;
}

struct InstallerCommand {
  bool silent = true;
  bool allow_fallback_ui = false;
  std::wstring profile;
  std::wstring user_dir;
};

bool ParseInstallerCommand(const wchar_t* command_line,
                           InstallerCommand* command) {
  if (!command_line || !command)
    return false;
  const auto tokens = SplitCommandLine(command_line);
  if (tokens.empty())
    return false;
  if (_wcsicmp(tokens[0].c_str(), L"/si") != 0 &&
      _wcsicmp(tokens[0].c_str(), L"/si-ui") != 0)
    return false;

  command->silent = true;
  command->allow_fallback_ui =
      _wcsicmp(tokens[0].c_str(), L"/si-ui") == 0;
  for (size_t i = 1; i < tokens.size(); ++i) {
    const std::wstring& token = tokens[i];
    if (_wcsicmp(token.c_str(), L"/t") == 0)
      command->profile = L"hant";
    else if (_wcsicmp(token.c_str(), L"/s") == 0)
      command->profile = L"hans";
    else if (_wcsicmp(token.c_str(), L"/hk") == 0)
      command->profile = L"hongkong";
    else if (_wcsicmp(token.c_str(), L"/mc") == 0)
      command->profile = L"macau";
    else if (_wcsicmp(token.c_str(), L"/sg") == 0)
      command->profile = L"singapore";
    else if (token.size() > 9 &&
             _wcsnicmp(token.c_str(), L"/userdir:", 9) == 0) {
      command->user_dir = token.substr(9);
    }
  }
  return true;
}

std::wstring TrimQuotes(std::wstring value) {
  if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"')
    value = value.substr(1, value.size() - 2);
  return value;
}

}  // namespace

static int Run(LPTSTR lpCmdLine);
static bool IsProcAdmin();
static int RestartAsAdmin(LPTSTR lpCmdLine);

int WINAPI _tWinMain(HINSTANCE hInstance,
                     HINSTANCE /*hPrevInstance*/,
                     LPTSTR lpstrCmdLine,
                     int /*nCmdShow*/) {
  HRESULT hRes = ::CoInitialize(NULL);
  ATLASSERT(SUCCEEDED(hRes));
  SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);

  AtlInitCommonControls(
      ICC_BAR_CLASSES);  // add flags to support other controls

  hRes = _Module.Init(NULL, hInstance);
  ATLASSERT(SUCCEEDED(hRes));

  LANGID langId = get_language_id();
  SetThreadUILanguage(langId);
  SetThreadLocale(langId);

  int nRet = Run(lpstrCmdLine);

  _Module.Term();
  ::CoUninitialize();

  return nRet;
}
int install(const std::wstring& profile, bool silent);
int uninstall(bool silent);
bool has_installed();

static std::wstring install_dir() {
  WCHAR exe_path[MAX_PATH] = {0};
  GetModuleFileNameW(GetModuleHandle(NULL), exe_path, _countof(exe_path));
  std::wstring dir(exe_path);
  size_t pos = dir.find_last_of(L"\\");
  dir.resize(pos);
  return dir;
}

// /i (and /si from the installer) install into the existing profile when one is
// recorded, otherwise Simplified Chinese. /si and /si-ui skip the options
// dialog; /si-ui still allows the Documents-folder fallback prompt because the
// interactive NSIS installer calls it on the user's behalf.
static int CustomInstall(bool installing,
                         bool silent = false,
                         bool allow_fallback_ui = false,
                         const std::wstring& forced_profile = std::wstring(),
                         const std::wstring& forced_user_dir = std::wstring()) {
  std::wstring profile = forced_profile.empty() ? L"hans" : forced_profile;
  std::wstring user_dir = forced_user_dir;

  const WCHAR KEY[] = WEASEL_REG_KEY;
  HKEY hKey;
  LSTATUS ret = RegOpenKey(HKEY_CURRENT_USER, KEY, &hKey);
  if (ret == ERROR_SUCCESS) {
    WCHAR value[32767] = {0};
    DWORD len = sizeof(value);
    DWORD type = 0;
    DWORD data = 0;
    ret =
        RegQueryValueEx(hKey, L"RimeUserDir", NULL, &type, (LPBYTE)value, &len);
    if (ret == ERROR_SUCCESS && type == REG_SZ && value[0] != L'\0') {
      if (forced_user_dir.empty())
        user_dir = value;
    }
    len = sizeof(value);
    ret = RegQueryValueEx(hKey, L"Profile", NULL, &type, (LPBYTE)value, &len);
    if (ret == ERROR_SUCCESS && type == REG_SZ && value[0] != L'\0') {
      if (forced_profile.empty())
        profile = value;
      if (installing)
        silent = true;
    } else {
      len = sizeof(data);
      ret = RegQueryValueEx(hKey, L"Hant", NULL, &type, (LPBYTE)&data, &len);
      if (ret == ERROR_SUCCESS && type == REG_DWORD) {
        if (forced_profile.empty())
          profile = (data != 0) ? L"hant" : L"hans";
        if (installing)
          silent = true;
      }
    }
    RegCloseKey(hKey);
  }
  bool _has_installed = !installing && has_installed();
  // /si-ui stays silent for the install itself but may show the fallback folder
  // prompt. A true silent run must never show a window.
  const bool show_ui = !silent || allow_fallback_ui;
  if (!silent && forced_user_dir.empty()) {
    InstallOptionsDialog dlg;
    dlg.installed = _has_installed;
    dlg.profile = profile;
    dlg.user_dir = user_dir;
    if (IDOK != dlg.DoModal()) {
      if (!installing)
        return 1;  // aborted by user
    } else {
      profile = dlg.profile;
      user_dir = dlg.user_dir;
      _has_installed = dlg.installed;
    }
  }

  fs::path selected;
  std::wstring user_dir_error;
  if (user_dir.empty()) {
    // First install (or the user explicitly chose "default"): the preferred
    // location is the redirected Documents known folder.
    if (!ResolveFirstInstallUserDirectory(show_ui, &selected,
                                          &user_dir_error)) {
      ReportSetupError(show_ui, user_dir_error);
      return 1;
    }
  } else if (!SelectExistingUserDirectory(fs::path(user_dir), show_ui,
                                           &selected, &user_dir_error)) {
    ReportSetupError(show_ui, user_dir_error);
    return 1;
  }
  user_dir = selected.wstring();

  if (!_has_installed || !forced_profile.empty()) {
    if (0 != install(profile, silent))
      return 1;
  }

  if (!WriteUserDirectory(user_dir)) {
    std::wstring message =
        std::wstring(SetupText(L"无法写入 RimeUserDir。",
                               L"無法寫入 RimeUserDir。",
                               L"Unable to write RimeUserDir.")) +
        L"\n" + user_dir;
    ReportSetupError(show_ui, message);
    return 1;
  }
  ret = SetRegKeyValue(HKEY_CURRENT_USER, KEY, L"Profile", profile.c_str(),
                       REG_SZ, false);
  if (ret != ERROR_SUCCESS) {
    std::wstring message =
        std::wstring(SetupText(L"无法写入 Profile。", L"無法寫入 Profile。",
                               L"Unable to write Profile.")) +
        L"\n" + std::to_wstring(ret);
    ReportSetupError(show_ui, message);
    return 1;
  }

  ret = SetRegKeyValue(HKEY_CURRENT_USER, KEY, L"Hant",
                       (profile == L"hant" ? 1 : 0), REG_DWORD, false);
  if (ret != ERROR_SUCCESS) {
    std::wstring message =
        std::wstring(SetupText(L"无法写入 Hant。", L"無法寫入 Hant。",
                               L"Unable to write Hant.")) +
        L"\n" + std::to_wstring(ret);
    ReportSetupError(show_ui, message);
    return 1;
  }
  if (_has_installed) {
    std::wstring dir(install_dir());
    std::thread th([dir]() {
      const std::wstring server = dir + L"\\" WEASEL_SERVER_EXE;
      ShellExecuteW(NULL, NULL, server.c_str(), L"/q", NULL, SW_SHOWNORMAL);
      Sleep(500);
      ShellExecuteW(NULL, NULL, server.c_str(), L"", NULL, SW_SHOWNORMAL);
      Sleep(500);
      ShellExecuteW(NULL, NULL, (dir + L"\\WeaselDeployer.exe").c_str(),
                    L"/deploy", NULL, SW_HIDE);
    });
    th.detach();
    MSG_BY_IDS(IDS_STR_MODIFY_SUCCESS_INFO, IDS_STR_MODIFY_SUCCESS_CAP,
               MB_ICONINFORMATION | MB_OK);
  }

  return 0;
}

// Explicit profile switches (/s, /t, /hk, /mc, /sg) stay silent. They still
// take part in the first-install user directory decision so every entry point
// lands in the same documented location.
static int InstallProfileWithUserDirectory(const std::wstring& profile,
                                           bool silent) {
  const std::wstring registered = RegisteredUserDir();
  fs::path selected;
  std::wstring error;
  if (registered.empty()) {
    if (!ResolveFirstInstallUserDirectory(false, &selected, &error)) {
      OutputDebugStringW((error + L"\n").c_str());
      return 1;
    }
  } else if (!SelectExistingUserDirectory(fs::path(registered), false,
                                          &selected, &error)) {
    OutputDebugStringW((error + L"\n").c_str());
    return 1;
  }
  if (0 != install(profile, silent))
    return 1;
  if (!WriteUserDirectory(selected.wstring())) {
    OutputDebugStringW(L"EndfieldIME Setup: unable to write RimeUserDir.\n");
    return 1;
  }
  return 0;
}

LPCTSTR GetParamByPrefix(LPCTSTR lpCmdLine, LPCTSTR prefix) {
  return (wcsncmp(lpCmdLine, prefix, wcslen(prefix)) == 0)
             ? (lpCmdLine + wcslen(prefix))
             : 0;
}

static int Run(LPTSTR lpCmdLine) {
  constexpr bool silent = true;
  while (*lpCmdLine == L' ' || *lpCmdLine == L'\t')
    ++lpCmdLine;
  // parameter /? or /help to show commandline args
  if (!wcscmp(L"/?", lpCmdLine) || !wcscmp(L"/help", lpCmdLine)) {
    WCHAR msg[1024] = {0};
    if (LoadString(GetModuleHandle(NULL), IDS_STR_HELP, msg,
                   sizeof(msg) / sizeof(TCHAR))) {
      std::wstring help(msg);
      help.append(
          L"\n\n/si  - 静默安装：沿用已有配置，不显示任何对话框（安装程序使用）"
            L"\n/si-ui - 静默安装，但允许文档目录不可用时弹出目录回退提示（交互式安装程序使用）");
      MessageBox(NULL, help.c_str(), L"EndfieldIME Setup",
                 MB_ICONINFORMATION | MB_OK);
    } else {
      MessageBox(
          NULL,
          L"Usage: WeaselSetup.exe [options]\n"
          L"/? or /help    - Show this help message\n"
          L"/u             - Uninstall EndfieldIME\n"
          L"/i             - Install EndfieldIME\n"
          L"/si            - Install EndfieldIME quietly (reuse profile)\n"
          L"/si-ui         - Quiet install, fallback folder prompt allowed\n"
          L"/s             - Install EndfieldIME (Simplified Chinese)\n"
          L"/t             - Install EndfieldIME (Traditional Chinese)\n"
          L"/hk            - Install EndfieldIME (Traditional Chinese, Hong "
          L"Kong)\n"
          L"/mc            - Install EndfieldIME (Traditional Chinese, Macao)\n"
          L"/sg            - Install EndfieldIME (Simplified Chinese, "
          L"Singapore)\n"
          L"/ls            - Set EndfieldIME language to Simplified Chinese\n"
          L"/lt            - Set EndfieldIME language to Traditional Chinese\n"
          L"/le            - Set EndfieldIME language to English\n"
          L"/eu            - Enable automatic update check\n"
          L"/du            - Disable automatic update check\n"
          L"/toggleime     - Toggle IME on open/close(ctrl+space)\n"
          L"/toggleascii   - Toggle ASCII on open/close(ctrl+space)\n"
          L"/testing       - Set update channel to testing\n"
          L"/release       - Set update channel to release\n"
          L"/userdir:<dir> - Set user directory\n",
          L"EndfieldIME Setup", MB_ICONINFORMATION | MB_OK);
    }
    return 0;
  }
  bool uninstalling = !wcscmp(L"/u", lpCmdLine);
  if (uninstalling) {
    if (IsProcAdmin())
      return uninstall(silent);
    else
      return RestartAsAdmin(lpCmdLine);
  }

  if (auto res = GetParamByPrefix(lpCmdLine, L"/userdir:")) {
    const fs::path requested(TrimQuotes(res));
    weasel::userdata::EnsureDirectoryOptions options;
    options.allow_existing = true;
    options.allow_non_empty = true;
    options.allow_reparse = true;
    const auto checked =
        weasel::userdata::EnsureWritableDirectory(requested, options);
    if (!checked.ok) {
      MessageBoxW(nullptr, checked.error.c_str(), L"EndfieldIME Setup",
                  MB_ICONERROR | MB_OK);
      return 1;
    }
    return WriteUserDirectory(checked.path.wstring()) ? 0 : 1;
  }

  if (!wcscmp(L"/ls", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY, L"Language",
                          L"chs", REG_SZ);
  } else if (!wcscmp(L"/lt", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY, L"Language",
                          L"cht", REG_SZ);
  } else if (!wcscmp(L"/le", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY, L"Language",
                          L"eng", REG_SZ);
  }

  if (!wcscmp(L"/eu", lpCmdLine) || !wcscmp(L"/du", lpCmdLine)) {
    const bool enable = !wcscmp(L"/eu", lpCmdLine);
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_UPDATE_REG_PATH_W,
                          L"CheckForUpdates", enable ? L"1" : L"0", REG_SZ);
  }

  if (!wcscmp(L"/toggleime", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"ToggleImeOnOpenClose", L"yes", REG_SZ);
  }
  if (!wcscmp(L"/toggleascii", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"ToggleImeOnOpenClose", L"no", REG_SZ);
  }
  if (!wcscmp(L"/testing", lpCmdLine) || !wcscmp(L"/release", lpCmdLine)) {
    const bool testing = !wcscmp(L"/testing", lpCmdLine);
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY, L"UpdateChannel",
                          testing ? L"testing" : L"release", REG_SZ);
  }

  if (!IsProcAdmin()) {
    return RestartAsAdmin(lpCmdLine);
  }

  InstallerCommand installer_command;
  if (ParseInstallerCommand(lpCmdLine, &installer_command)) {
    return CustomInstall(true, installer_command.silent,
                         installer_command.allow_fallback_ui,
                         installer_command.profile, installer_command.user_dir);
  }

  bool hans = !wcscmp(L"/s", lpCmdLine);
  if (hans)
    return InstallProfileWithUserDirectory(L"hans", silent);
  bool hant = !wcscmp(L"/t", lpCmdLine);
  if (hant)
    return InstallProfileWithUserDirectory(L"hant", silent);
  bool hongkong = !wcscmp(L"/hk", lpCmdLine);
  if (hongkong)
    return InstallProfileWithUserDirectory(L"hongkong", silent);
  bool macau = !wcscmp(L"/mc", lpCmdLine);
  if (macau)
    return InstallProfileWithUserDirectory(L"macau", silent);
  bool singapore = !wcscmp(L"/sg", lpCmdLine);
  if (singapore)
    return InstallProfileWithUserDirectory(L"singapore", silent);
  const bool silent_install = !wcscmp(L"/si", lpCmdLine);
  const bool installing = silent_install || !wcscmp(L"/i", lpCmdLine);
  return CustomInstall(installing, silent_install);
}

// https://learn.microsoft.com/zh-cn/windows/win32/api/securitybaseapi/nf-securitybaseapi-checktokenmembership
bool IsProcAdmin() {
  BOOL b = FALSE;
  SID_IDENTIFIER_AUTHORITY NtAuthority = SECURITY_NT_AUTHORITY;
  PSID AdministratorsGroup;
  b = AllocateAndInitializeSid(&NtAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                               DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                               &AdministratorsGroup);

  if (b) {
    if (!CheckTokenMembership(NULL, AdministratorsGroup, &b)) {
      b = FALSE;
    }
    FreeSid(AdministratorsGroup);
  }

  return (b);
}

int RestartAsAdmin(LPTSTR lpCmdLine) {
  SHELLEXECUTEINFO execInfo{0};
  TCHAR path[MAX_PATH];
  GetModuleFileName(GetModuleHandle(NULL), path, _countof(path));
  execInfo.lpFile = path;
  execInfo.lpParameters = lpCmdLine;
  execInfo.lpVerb = _T("runas");
  execInfo.cbSize = sizeof(execInfo);
  execInfo.nShow = SW_SHOWNORMAL;
  execInfo.fMask = SEE_MASK_NOASYNC | SEE_MASK_NOCLOSEPROCESS;
  execInfo.hwnd = NULL;
  execInfo.hProcess = NULL;
  if (::ShellExecuteEx(&execInfo) && execInfo.hProcess != NULL) {
    ::WaitForSingleObject(execInfo.hProcess, INFINITE);
    DWORD dwExitCode = 0;
    ::GetExitCodeProcess(execInfo.hProcess, &dwExitCode);
    ::CloseHandle(execInfo.hProcess);
    return dwExitCode;
  }
  return -1;
}
