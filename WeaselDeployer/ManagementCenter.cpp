#include "stdafx.h"
#include "ManagementCenter.h"

#include <bcrypt.h>
#include <shobjidl.h>
#pragma warning(disable : 4005)
#include <rime_api.h>
#pragma warning(default : 4005)
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace weasel::deployer {
namespace {
namespace fs = std::filesystem;
constexpr wchar_t kManifest[] = L"Endfield-backup.tsv";
constexpr char kVersion[] = "ENDFIELD-BACKUP\t1";
constexpr size_t kMaxFiles = 1024;
constexpr uintmax_t kYamlLimit = 1024 * 1024;
constexpr int kImportFolder = 1001, kExport = 1002, kRestore = 1003,
              kAppearance = 1004, kClassic = 1005, kDictionary = 1006,
              kFileList = 1007, kImportFile = 1008;

class Error {
 public:
  explicit Error(std::wstring message) : message_(std::move(message)) {}
  const wchar_t* what() const { return message_.c_str(); }

 private:
  std::wstring message_;
};

struct OrdinalLess {
  bool operator()(const std::wstring& a, const std::wstring& b) const {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) ==
           CSTR_LESS_THAN;
  }
};

bool Same(const std::wstring& a, const std::wstring& b) {
  return !OrdinalLess{}(a, b) && !OrdinalLess{}(b, a);
}

bool EndsWith(const std::wstring& s, std::wstring_view suffix) {
  return s.size() >= suffix.size() &&
         Same(s.substr(s.size() - suffix.size()), std::wstring(suffix));
}

std::string Utf8(const std::wstring& input) {
  if (input.empty())
    return {};
  const auto n = static_cast<int>(input.size());
  const int size =
      WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), n,
                          nullptr, 0, nullptr, nullptr);
  if (size <= 0)
    throw Error(L"无法编码文件名。");
  std::string result(size, '\0');
  if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), n,
                          result.data(), size, nullptr, nullptr) != size)
    throw Error(L"无法编码文件名。");
  return result;
}

std::wstring Wide(const std::string& input) {
  if (input.empty())
    return {};
  const auto n = static_cast<int>(input.size());
  const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                       input.data(), n, nullptr, 0);
  if (size <= 0)
    throw Error(L"文件名或配置不是有效的 UTF-8。");
  std::wstring result(size, L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), n,
                          result.data(), size) != size)
    throw Error(L"文件名或配置不是有效的 UTF-8。");
  return result;
}

bool SafeName(const std::wstring& name) {
  if (name.empty() || name.size() > 200 || name.back() == L'.' ||
      name.back() == L' ' ||
      name.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos ||
      std::any_of(name.begin(), name.end(), [](wchar_t ch) { return ch < 32; }))
    return false;
  // DOS devices are special even with an extension. Do not accept their
  // aliases.
  const auto dot = name.find(L'.');
  auto base = name.substr(0, dot);
  while (!base.empty() && base.back() == L' ')
    base.pop_back();
  if (Same(base, L"CON") || Same(base, L"PRN") || Same(base, L"AUX") ||
      Same(base, L"NUL"))
    return false;
  if (base.size() == 4 &&
      (Same(base.substr(0, 3), L"COM") || Same(base.substr(0, 3), L"LPT")) &&
      std::wstring_view(L"0123456789¹²³").find(base.back()) !=
          std::wstring_view::npos)
    return false;
  return true;
}

bool IsRecipe(const std::wstring& name) {
  return SafeName(name) &&
         (EndsWith(name, L".schema.yaml") || EndsWith(name, L".dict.yaml"));
}

bool IsBackupName(const std::wstring& name) {
  // Keep the first version limited to root-level Rime source and settings YAML.
  // Runtime state, binaries, scripts, sync directories, and user DBs are
  // excluded.
  static const std::set<std::wstring, OrdinalLess> core = {
      L"default.yaml", L"default.custom.yaml", L"weasel.yaml",
      L"weasel.custom.yaml", L"endfield.appearance.yaml"};
  return IsRecipe(name) ||
         (SafeName(name) &&
          (EndsWith(name, L".custom.yaml") || core.count(name) != 0));
}

DWORD Attributes(const fs::path& path) {
  const DWORD attrs = GetFileAttributesW(path.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) {
    const DWORD err = GetLastError();
    if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND)
      throw Error(L"无法检查路径：\n" + path.wstring());
  }
  return attrs;
}

void CheckDirectory(const fs::path& path) {
  if (!path.is_absolute() || path.lexically_normal() != path ||
      path.root_name().native().size() != 2 ||
      path.root_name().native().back() != L':')
    throw Error(L"请选择本地磁盘上的目录：\n" + path.wstring());
  fs::path current = path.root_path();
  for (const auto& component : path.relative_path()) {
    if (component.empty())
      continue;
    if (!SafeName(component.native()))
      throw Error(L"目录包含不支持的名称：\n" + path.wstring());
    current /= component;
    const DWORD attrs = Attributes(current);
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
      throw Error(L"目录不存在或包含链接/重解析点：\n" + current.wstring());
  }
}

bool CheckFile(const fs::path& path) {
  CheckDirectory(path.parent_path());
  if (!SafeName(path.filename().native()))
    throw Error(L"不支持的文件名：\n" + path.wstring());
  const DWORD attrs = Attributes(path);
  if (attrs == INVALID_FILE_ATTRIBUTES)
    return false;
  if (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
               FILE_ATTRIBUTE_DEVICE))
    throw Error(L"文件不是普通文件或是链接：\n" + path.wstring());
  return true;
}

struct FileHash {
  BCRYPT_ALG_HANDLE algorithm{};
  BCRYPT_HASH_HANDLE hash{};
  std::vector<unsigned char> state;
  ~FileHash() {
    if (hash)
      BCryptDestroyHash(hash);
    if (algorithm)
      BCryptCloseAlgorithmProvider(algorithm, 0);
  }
};

std::string Sha256(const fs::path& path) {
  if (!CheckFile(path))
    throw Error(L"文件不存在：\n" + path.wstring());
  FileHash hasher;
  DWORD object_size = 0, done = 0;
  unsigned char digest[32];
  if (BCryptOpenAlgorithmProvider(&hasher.algorithm, BCRYPT_SHA256_ALGORITHM,
                                  nullptr, 0) < 0 ||
      BCryptGetProperty(hasher.algorithm, BCRYPT_OBJECT_LENGTH,
                        reinterpret_cast<PUCHAR>(&object_size),
                        sizeof(object_size), &done, 0) < 0)
    throw Error(L"无法初始化 SHA-256。");
  hasher.state.resize(object_size);
  if (BCryptCreateHash(hasher.algorithm, &hasher.hash, hasher.state.data(),
                       object_size, nullptr, 0, 0) < 0)
    throw Error(L"无法建立校验和。");
  std::ifstream input(path, std::ios::binary);
  if (!input)
    throw Error(L"无法读取：\n" + path.wstring());
  unsigned char buffer[32 * 1024];
  while (input) {
    input.read(reinterpret_cast<char*>(buffer), sizeof(buffer));
    const auto count = input.gcount();
    if (count > 0 &&
        BCryptHashData(hasher.hash, buffer, static_cast<ULONG>(count), 0) < 0)
      throw Error(L"无法计算校验和。");
  }
  if (input.bad() || !input.eof() ||
      BCryptFinishHash(hasher.hash, digest, sizeof(digest), 0) < 0)
    throw Error(L"无法计算校验和：\n" + path.wstring());
  constexpr char hex[] = "0123456789abcdef";
  std::string out;
  for (unsigned char value : digest) {
    out += hex[value >> 4];
    out += hex[value & 15];
  }
  return out;
}

struct Handle {
  explicit Handle(HANDLE handle) : value(handle) {}
  ~Handle() {
    if (value != INVALID_HANDLE_VALUE)
      CloseHandle(value);
  }
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  HANDLE value;
};

// Copy the default byte stream only: do not copy alternate streams, attributes,
// links or ACLs from a source file. The new file inherits local permissions.
void CopyBytes(const fs::path& source, const fs::path& target) {
  if (!CheckFile(source) || CheckFile(target))
    throw Error(L"复制文件时源文件缺失或目标已存在：\n" + target.wstring());
  Handle input(CreateFileW(
      source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
      FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
  BY_HANDLE_FILE_INFORMATION info{};
  if (input.value == INVALID_HANDLE_VALUE ||
      !GetFileInformationByHandle(input.value, &info) ||
      (info.dwFileAttributes &
       (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
    throw Error(L"无法安全打开：\n" + source.wstring());
  Handle output(CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (output.value == INVALID_HANDLE_VALUE)
    throw Error(L"无法建立：\n" + target.wstring());
  char buffer[32 * 1024];
  for (;;) {
    DWORD read = 0, written = 0;
    if (!ReadFile(input.value, buffer, sizeof(buffer), &read, nullptr))
      throw Error(L"读取失败：\n" + source.wstring());
    if (!read)
      break;
    if (!WriteFile(output.value, buffer, read, &written, nullptr) ||
        written != read)
      throw Error(L"写入失败：\n" + target.wstring());
  }
  if (!FlushFileBuffers(output.value))
    throw Error(L"无法保存：\n" + target.wstring());
}

std::wstring UniqueName() {
  GUID guid{};
  wchar_t name[40]{};
  if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, 40))
    throw Error(L"无法创建唯一的临时目录名称。");
  const std::wstring text(name);
  return text.substr(1, text.size() - 2);
}

class StagingDir {
 public:
  StagingDir(const fs::path& parent, const wchar_t* prefix) {
    CheckDirectory(parent);
    path = parent / (std::wstring(prefix) + UniqueName());
    if (!CreateDirectoryW(path.c_str(), nullptr))
      throw Error(L"无法创建暂存目录：\n" + path.wstring());
  }
  ~StagingDir() {
    if (!keep && GetFileAttributesW(path.c_str()) == FILE_ATTRIBUTE_DIRECTORY) {
      std::error_code ignored;
      fs::remove_all(path, ignored);
    }
  }
  StagingDir(const StagingDir&) = delete;
  StagingDir& operator=(const StagingDir&) = delete;
  fs::path path;
  bool keep = false;
};

struct FileEntry {
  std::wstring name;
  std::string checksum;
};

std::vector<FileEntry> Enumerate(const fs::path& root,
                                 bool (*include)(const std::wstring&)) {
  CheckDirectory(root);
  std::vector<FileEntry> entries;
  std::set<std::wstring, OrdinalLess> names;
  for (const auto& item : fs::directory_iterator(root)) {
    const auto name = item.path().filename().native();
    if (!include(name))
      continue;
    if (!CheckFile(item.path()))
      continue;
    if (!names.insert(name).second)
      throw Error(L"目录包含大小写冲突的文件名：\n" + name);
    entries.push_back({name, {}});
    if (entries.size() > kMaxFiles)
      throw Error(L"支持的文件超过 1024 个，请先整理目录。");
  }
  std::sort(entries.begin(), entries.end(),
            [](const FileEntry& a, const FileEntry& b) {
              return OrdinalLess{}(a.name, b.name);
            });
  return entries;
}

fs::path PickPath(HWND owner,
                  const wchar_t* title,
                  bool folder,
                  const wchar_t* pattern = L"*.yaml") {
  CComPtr<IFileOpenDialog> dialog;
  if (FAILED(dialog.CoCreateInstance(CLSID_FileOpenDialog)))
    throw Error(L"无法打开系统文件选择器。");
  DWORD options = 0;
  dialog->GetOptions(&options);
  dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                     FOS_NODEREFERENCELINKS |
                     (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
  if (!folder) {
    const COMDLG_FILTERSPEC type{L"支持的文件", pattern};
    dialog->SetFileTypes(1, &type);
  }
  dialog->SetTitle(title);
  const HRESULT result = dialog->Show(owner);
  if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED))
    return {};
  if (FAILED(result))
    throw Error(L"无法完成选择。");
  CComPtr<IShellItem> item;
  PWSTR raw = nullptr;
  if (FAILED(dialog->GetResult(&item)) ||
      FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)))
    throw Error(L"无法获取所选路径。");
  const fs::path path(raw);
  CoTaskMemFree(raw);
  return path;
}

struct DialogTemplate {
  DLGTEMPLATE dialog;
  WORD menu, window_class, title;
};

HWND Control(HWND dialog,
             const wchar_t* type,
             const wchar_t* text,
             DWORD style,
             int id,
             int x,
             int y,
             int width,
             int height,
             DWORD extended = 0) {
  RECT rc{x, y, x + width, y + height};
  MapDialogRect(dialog, &rc);
  HWND control =
      CreateWindowExW(extended, type, text, WS_CHILD | WS_VISIBLE | style,
                      rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                      dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                      GetModuleHandleW(nullptr), nullptr);
  SendMessageW(control, WM_SETFONT,
               reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),
               TRUE);
  return control;
}

void CenterDialog(HWND window) {
  const HWND owner = GetWindow(window, GW_OWNER);
  MONITORINFO monitor{sizeof(MONITORINFO)};
  if (!GetMonitorInfoW(
          MonitorFromWindow(owner ? owner : window, MONITOR_DEFAULTTOPRIMARY),
          &monitor))
    return;
  RECT bounds = monitor.rcWork, rect{};
  if (owner)
    GetWindowRect(owner, &bounds);
  GetWindowRect(window, &rect);
  const int width = rect.right - rect.left, height = rect.bottom - rect.top;
  const int x = (std::max)(monitor.rcWork.left,
                           (std::min)((bounds.left + bounds.right - width) / 2,
                                      monitor.rcWork.right - width));
  const int y = (std::max)(monitor.rcWork.top,
                           (std::min)((bounds.top + bounds.bottom - height) / 2,
                                      monitor.rcWork.bottom - height));
  SetWindowPos(window, nullptr, x, y, 0, 0,
               SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

struct Picker {
  const wchar_t* title;
  const wchar_t* help;
  const std::vector<FileEntry>& entries;
  std::vector<size_t> chosen;
};

INT_PTR CALLBACK PickerProc(HWND dialog,
                            UINT message,
                            WPARAM wparam,
                            LPARAM lparam) {
  auto* state = reinterpret_cast<Picker*>(GetWindowLongPtrW(dialog, DWLP_USER));
  if (message == WM_INITDIALOG) {
    state = reinterpret_cast<Picker*>(lparam);
    SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
    SetWindowTextW(dialog, state->title);
    Control(dialog, L"STATIC", state->help, 0, -1, 10, 9, 280, 28);
    HWND list = Control(
        dialog, L"LISTBOX", L"",
        WS_TABSTOP | WS_VSCROLL | LBS_MULTIPLESEL | LBS_NOINTEGRALHEIGHT,
        kFileList, 10, 39, 280, 117, WS_EX_CLIENTEDGE);
    SendMessageW(list, LB_INITSTORAGE,
                 static_cast<WPARAM>(state->entries.size()), 0);
    for (const auto& entry : state->entries)
      SendMessageW(list, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(entry.name.c_str()));
    SendMessageW(list, LB_SETSEL, TRUE, -1);
    Control(dialog, L"BUTTON", L"继续", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK,
            174, 164, 54, 17);
    Control(dialog, L"BUTTON", L"取消", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL,
            236, 164, 54, 17);
    CenterDialog(dialog);
    return TRUE;
  }
  if (message == WM_COMMAND && state) {
    if (LOWORD(wparam) == IDOK) {
      for (size_t i = 0; i < state->entries.size(); ++i) {
        if (SendDlgItemMessageW(dialog, kFileList, LB_GETSEL, i, 0) > 0)
          state->chosen.push_back(i);
      }
      if (state->chosen.empty()) {
        MessageBoxW(dialog, L"请至少选择一个文件。", L"EndfieldIME",
                    MB_OK | MB_ICONINFORMATION);
        return TRUE;
      }
      EndDialog(dialog, IDOK);
      return TRUE;
    }
    if (LOWORD(wparam) == IDCANCEL) {
      EndDialog(dialog, IDCANCEL);
      return TRUE;
    }
  }
  return FALSE;
}

INT_PTR ShowDialog(HWND owner,
                   short width,
                   short height,
                   DLGPROC proc,
                   LPARAM value) {
  alignas(DWORD) const DialogTemplate data{
      {WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 0,
       0, width, height},
      0,
      0,
      0};
  return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &data.dialog, owner,
                                 proc, value);
}

std::vector<FileEntry> ChooseFiles(HWND owner,
                                   const wchar_t* title,
                                   const wchar_t* help,
                                   const std::vector<FileEntry>& entries) {
  if (entries.empty())
    throw Error(L"没有可处理的文件。");
  Picker state{title, help, entries, {}};
  state.chosen.reserve(entries.size());
  const auto result =
      ShowDialog(owner, 300, 190, PickerProc, reinterpret_cast<LPARAM>(&state));
  if (result == -1)
    throw Error(L"无法创建文件选择窗口。");
  std::vector<FileEntry> selected;
  if (result == IDOK)
    for (size_t i : state.chosen)
      selected.push_back(entries[i]);
  return selected;
}

std::string ReadBounded(const fs::path& path,
                        uintmax_t limit,
                        bool prefix = false) {
  if (!CheckFile(path))
    throw Error(L"文件不存在：\n" + path.wstring());
  const auto size = fs::file_size(path);
  if (!prefix && size > limit)
    throw Error(L"文件过大：\n" + path.wstring());
  std::string value(static_cast<size_t>((std::min)(size, limit)), '\0');
  std::ifstream stream(path, std::ios::binary);
  if (!stream ||
      (value.size() &&
       !stream.read(value.data(), static_cast<std::streamsize>(value.size()))))
    throw Error(L"无法读取：\n" + path.wstring());
  if (value.find('\0') != std::string::npos)
    throw Error(L"文件含无效字符：\n" + path.wstring());
  return value;
}

struct Config {
  Config(const fs::path& origin, bool dict) : api(rime_get_api()) {
    if (!api || !RIME_API_AVAILABLE(api, config_load_string) ||
        !RIME_API_AVAILABLE(api, config_begin_list))
      throw Error(L"当前 Rime 版本不支持方案文件检查。");
    auto text = ReadBounded(origin, kYamlLimit, dict);
    if (dict) {
      // A Rime dictionary is a YAML header followed by a non-YAML word table.
      auto end = text.find("\n...\n");
      const auto crlf = text.find("\n...\r\n");
      if (crlf != std::string::npos && (end == std::string::npos || crlf < end))
        end = crlf;
      if (end == std::string::npos && text.size() >= 4 &&
          text.compare(text.size() - 4, 4, "\n...") == 0)
        end = text.size() - 4;
      if (end == std::string::npos)
        throw Error(L"无法读取词典 YAML 头（缺少独立的 ... 结束行）：\n" +
                    origin.wstring());
      text.resize(end + 4);
    }
    if (!api->config_init(&value))
      throw Error(L"无法创建 Rime 配置解析器。");
    if (!api->config_load_string(&value, text.c_str())) {
      api->config_close(&value);
      throw Error(L"无法解析 YAML：\n" + origin.wstring());
    }
  }
  ~Config() { api->config_close(&value); }
  Config(const Config&) = delete;
  Config& operator=(const Config&) = delete;
  std::wstring Get(const char* key) {
    const char* text = api->config_get_cstring(&value, key);
    return text ? Wide(text) : L"";
  }
  std::vector<std::wstring> List(const char* key) {
    RimeConfigIterator iterator{};
    std::vector<std::wstring> result;
    if (api->config_begin_list(&iterator, &value, key)) {
      try {
        while (api->config_next(&iterator))
          result.push_back(Get(iterator.path));
      } catch (...) {
        api->config_end(&iterator);
        throw;
      }
      api->config_end(&iterator);
    }
    return result;
  }
  RimeApi* api;
  RimeConfig value{};
};

void FindDependencies(const fs::path& origin,
                      const std::wstring& name,
                      std::set<std::wstring, OrdinalLess>& dependencies) {
  const bool dict = EndsWith(name, L".dict.yaml");
  const std::wstring extension = dict ? L".dict.yaml" : L".schema.yaml";
  Config config(origin, dict);
  const auto id = config.Get(dict ? "name" : "schema/schema_id");
  if (id.empty() || !SafeName(id) || !Same(id + extension, name))
    throw Error(L"文件名必须与 YAML 中的方案 ID 或词典名一致：\n" + name);
  const auto add = [&](const std::wstring& id, const wchar_t* suffix) {
    if (id.empty())
      return;
    const auto dependency = id + suffix;
    if (!SafeName(id) || !IsRecipe(dependency))
      throw Error(L"依赖名不受支持：\n" + id);
    if (!Same(dependency, name))
      dependencies.insert(dependency);
  };
  for (const auto& dependency :
       config.List(dict ? "import_tables" : "schema/dependencies"))
    add(dependency, extension.c_str());
  if (!dict)
    add(config.Get("translator/dictionary"), L".dict.yaml");
}

struct Change {
  fs::path target;
  fs::path payload;
  fs::path original;
  std::string after;
  std::string before;
  bool applied = false;
};

// Each successful rename is tracked separately. No file is touched until all
// payloads, conflicts, and pre-operation checks are complete.
void ApplyChanges(const ManagementCenterCallbacks& callbacks,
                  StagingDir& stage,
                  std::vector<Change>& changes,
                  const std::function<void()>& preflight = {}) {
  if (!callbacks.run_maintenance)
    throw Error(L"此入口没有部署和维护功能。");
  const auto operation = [&]() -> int {
    if (preflight)
      preflight();
    for (const auto& change : changes) {
      const bool present = CheckFile(change.target);
      if (present != !change.before.empty() ||
          (present && Sha256(change.target) != change.before))
        throw Error(L"确认后目标文件发生变化，未继续操作：\n" +
                    change.target.wstring());
      if (present) {
        CopyBytes(change.target, change.original);
        if (Sha256(change.original) != change.before)
          throw Error(L"无法保存操作前文件：\n" + change.target.wstring());
      }
    }
    for (auto& change : changes) {
      const bool present = CheckFile(change.target);
      if (present != !change.before.empty() ||
          (present && Sha256(change.target) != change.before))
        throw Error(L"确认后目标文件发生变化，未继续操作：\n" +
                    change.target.wstring());
      // Mark before the atomic rename: a post-rename error must still be
      // undone.
      change.applied = true;
      if (!MoveFileExW(change.payload.c_str(), change.target.c_str(),
                       MOVEFILE_WRITE_THROUGH |
                           (present ? MOVEFILE_REPLACE_EXISTING : 0)))
        throw Error(L"无法安全写入：\n" + change.target.wstring());
    }
    return 0;
  };
  const auto rollback = [&]() {
    bool failed = false;
    for (auto it = changes.rbegin(); it != changes.rend(); ++it) {
      auto& change = *it;
      if (!change.applied)
        continue;
      try {
        const bool present = CheckFile(change.target);
        const auto current = present ? Sha256(change.target) : std::string{};
        if (current == change.before) {
          change.applied = false;
          continue;
        }
        if (present && current != change.after)
          throw Error(L"目标已被其他程序修改。");
        if (change.before.empty()) {
          if (present && !DeleteFileW(change.target.c_str()))
            throw Error(L"无法移除新增文件。");
        } else {
          if (Sha256(change.original) != change.before ||
              !MoveFileExW(change.original.c_str(), change.target.c_str(),
                           MOVEFILE_WRITE_THROUGH |
                               (present ? MOVEFILE_REPLACE_EXISTING : 0)))
            throw Error(L"无法恢复原始文件。");
        }
        change.applied = false;
      } catch (...) {
        failed = true;
      }
    }
    stage.keep = failed;
    if (failed)
      throw std::runtime_error("EndfieldIME management rollback failed");
  };
  try {
    if (callbacks.run_maintenance(operation, rollback) != 0) {
      if (stage.keep)
        throw Error(L"部分文件无法回滚。请保留恢复目录：\n" +
                    stage.path.wstring());
      throw Error(L"写入或部署失败，已尝试回滚。");
    }
  } catch (...) {
    if (stage.keep)
      throw Error(L"部分文件无法回滚。请保留恢复目录：\n" +
                  stage.path.wstring());
    throw;
  }
}

std::wstring Summary(const std::set<std::wstring, OrdinalLess>& names) {
  std::wstring message;
  size_t shown = 0;
  for (const auto& name : names) {
    if (shown++ == 12) {
      message += L"\n……共 " + std::to_wstring(names.size()) + L" 项";
      break;
    }
    message += L"\n" + name;
  }
  return message;
}

void CheckDependencies(
    const ManagementCenterCallbacks& callbacks,
    const std::set<std::wstring, OrdinalLess>& staged,
    const std::set<std::wstring, OrdinalLess>& dependencies) {
  std::set<std::wstring, OrdinalLess> missing;
  for (const auto& name : dependencies) {
    if (staged.count(name) || CheckFile(callbacks.user_data_dir / name) ||
        (!callbacks.shared_data_dir.empty() &&
         CheckFile(callbacks.shared_data_dir / name)))
      continue;
    missing.insert(name);
  }
  if (!missing.empty())
    throw Error(L"缺少下列方案或词典依赖，现有设置未修改：" + Summary(missing));
}

void ImportRecipes(HWND owner,
                   const ManagementCenterCallbacks& callbacks,
                   bool folder) {
  const auto source =
      PickPath(owner,
               folder ? L"选择包含方案和配套词典的文件夹"
                      : L"选择一个 .schema.yaml 或 .dict.yaml 文件",
               folder);
  if (source.empty())
    return;
  const fs::path root = folder ? source : source.parent_path();
  const auto single = source.filename().native();
  if (!folder && (!IsRecipe(single) || !CheckFile(source)))
    throw Error(L"请选择普通的方案或词典 YAML。");
  auto selected =
      folder ? Enumerate(root, IsRecipe) : std::vector<FileEntry>{{single, {}}};
  if (selected.empty())
    throw Error(L"所选位置没有可导入的方案或词典 YAML。");
  CheckDirectory(callbacks.user_data_dir);
  StagingDir stage(callbacks.user_data_dir, L"endfield-transaction-");
  std::vector<Change> changes;
  std::set<std::wstring, OrdinalLess> staged, dependencies, conflicts,
      installed;
  for (const auto& entry : selected) {
    const auto payload =
        stage.path / (std::to_wstring(changes.size()) + L".new");
    const auto target = callbacks.user_data_dir / entry.name;
    const bool user_exists = CheckFile(target);
    const auto shared = callbacks.shared_data_dir / entry.name;
    const bool shared_exists =
        !callbacks.shared_data_dir.empty() && CheckFile(shared);
    if (user_exists || shared_exists) {
      if (Sha256(root / entry.name) != Sha256(user_exists ? target : shared))
        conflicts.insert(entry.name);
      else
        installed.insert(entry.name);
      continue;
    }
    CopyBytes(root / entry.name, payload);
    FindDependencies(payload, entry.name, dependencies);
    staged.insert(entry.name);
    changes.push_back({target, payload, {}, Sha256(payload), {}});
  }
  if (!conflicts.empty())
    throw Error(L"同名文件内容不同，本次没有导入任何文件：" +
                Summary(conflicts));
  const auto preflight = [&] {
    CheckDependencies(callbacks, staged, dependencies);
    for (const auto& name : staged) {
      if (!callbacks.shared_data_dir.empty() &&
          CheckFile(callbacks.shared_data_dir / name))
        throw Error(L"共享目录出现同名文件，未继续导入：\n" + name);
    }
  };
  preflight();
  if (changes.empty())
    throw Error(L"所选文件已存在且内容相同，无需导入。");
  std::wstring text =
      L"只导入以下新文件，不覆盖已有设置、不改变默认方案：" + Summary(staged);
  if (!installed.empty())
    text += L"\n\n以下文件已安装，将保留：" + Summary(installed);
  text +=
      L"\n\n已检查常见的方案和词典依赖。脚本、插件和其他资源不随此入口安装。只"
      L"导入你信任的方案。";
  if (MessageBoxW(owner, text.c_str(), L"确认导入方案",
                  MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
    return;
  ApplyChanges(callbacks, stage, changes, preflight);
  MessageBoxW(owner, L"导入和部署完成。可在「经典设置」中启用新方案。",
              L"EndfieldIME", MB_OK | MB_ICONINFORMATION);
}

void ExportBackup(HWND owner, const ManagementCenterCallbacks& callbacks) {
  const auto entries =
      ChooseFiles(owner, L"选择要备份的配置",
                  L"选择 Rime 顶层设置、方案和配套词典 "
                  L"YAML。\n不含用户词库、同步内容、脚本或编译缓存。",
                  Enumerate(callbacks.user_data_dir, IsBackupName));
  if (entries.empty())
    return;
  const auto parent = PickPath(owner, L"选择新备份目录的保存位置", true);
  if (parent.empty())
    return;
  CheckDirectory(parent);
  for (auto at = parent; !at.empty(); at = at.parent_path()) {
    if (Same(at.native(), callbacks.user_data_dir.native()))
      throw Error(L"请将备份存放到 Rime 用户目录之外。");
    if (at == at.root_path())
      break;
  }
  StagingDir stage(parent, L"endfield-backup-staging-");
  std::ofstream manifest(stage.path / kManifest, std::ios::binary);
  if (!manifest)
    throw Error(L"无法写入备份清单。");
  manifest << kVersion << '\n';
  for (const auto& entry : entries) {
    const auto target = stage.path / entry.name;
    CopyBytes(callbacks.user_data_dir / entry.name, target);
    manifest << Sha256(target) << '\t' << Utf8(entry.name) << '\n';
  }
  manifest.close();
  if (!manifest)
    throw Error(L"备份清单写入失败。");
  const auto final_dir = parent / (L"Endfield-backup-" + UniqueName());
  if (!MoveFileExW(stage.path.c_str(), final_dir.c_str(),
                   MOVEFILE_WRITE_THROUGH))
    throw Error(L"无法发布备份目录。现有备份未修改。");
  const auto text = L"已备份 " + std::to_wstring(entries.size()) +
                    L" 个文件：\n" + final_dir.wstring();
  MessageBoxW(owner, text.c_str(), L"EndfieldIME", MB_OK | MB_ICONINFORMATION);
}

std::vector<FileEntry> ReadManifest(const fs::path& path) {
  if (!Same(path.filename().native(), kManifest))
    throw Error(L"请选择 Endfield-backup.tsv。");
  const auto text = ReadBounded(path, kYamlLimit);
  size_t begin = text.find('\n');
  if (begin == std::string::npos || text.substr(0, begin) != kVersion)
    throw Error(L"备份清单版本不受支持。");
  ++begin;
  std::vector<FileEntry> entries;
  std::set<std::wstring, OrdinalLess> names;
  while (begin < text.size()) {
    const size_t end = text.find('\n', begin);
    if (end == std::string::npos || end - begin <= 65 ||
        text[begin + 64] != '\t')
      throw Error(L"无效的备份清单行。");
    const std::string hash = text.substr(begin, 64);
    const auto name = Wide(text.substr(begin + 65, end - begin - 65));
    if (hash.find_first_not_of("0123456789abcdef") != std::string::npos ||
        !IsBackupName(name) || !names.insert(name).second)
      throw Error(L"备份清单含不支持的路径、重复文件名或校验和。");
    entries.push_back({name, hash});
    if (entries.size() > kMaxFiles)
      throw Error(L"备份清单文件过多。");
    begin = end + 1;
  }
  return entries;
}

void RestoreBackup(HWND owner, const ManagementCenterCallbacks& callbacks) {
  const auto path = PickPath(owner, L"选择配置备份清单", false, kManifest);
  if (path.empty())
    return;
  const auto entries = ChooseFiles(owner, L"选择要恢复的配置",
                                   L"取消选择不需要的文件。所选文件将先校验。\n"
                                   L"如有同名冲突，下一步可选择保留现有设置。",
                                   ReadManifest(path));
  if (entries.empty())
    return;
  StagingDir stage(callbacks.user_data_dir, L"endfield-transaction-");
  std::vector<Change> changes;
  std::set<std::wstring, OrdinalLess> conflicts;
  for (const auto& entry : entries) {
    const auto stem = std::to_wstring(changes.size());
    const auto payload = stage.path / (stem + L".new");
    const auto original = stage.path / (L"原文件-" + entry.name);
    const auto target = callbacks.user_data_dir / entry.name;
    CopyBytes(path.parent_path() / entry.name, payload);
    if (Sha256(payload) != entry.checksum)
      throw Error(L"校验失败，原有设置未修改：\n" + entry.name);
    std::string before;
    if (CheckFile(target)) {
      before = Sha256(target);
      if (before == entry.checksum) {
        if (!DeleteFileW(payload.c_str()))
          throw Error(L"无法清理已存在的暂存文件。");
        continue;
      }
      conflicts.insert(entry.name);
    }
    changes.push_back(
        {target, payload, original, entry.checksum, std::move(before)});
  }
  if (!conflicts.empty()) {
    const auto text = L"这些文件与现有设置不同：" + Summary(conflicts) +
                      L"\n\n是：替换所列文件。\n否：保留现有设置，仅恢复缺少的"
                      L"文件。\n取消：退出恢复。";
    const int answer =
        MessageBoxW(owner, text.c_str(), L"处理同名配置文件",
                    MB_YESNOCANCEL | MB_DEFBUTTON2 | MB_ICONWARNING);
    if (answer == IDNO) {
      changes.erase(std::remove_if(changes.begin(), changes.end(),
                                   [](const Change& entry) {
                                     return !entry.before.empty();
                                   }),
                    changes.end());
    } else if (answer != IDYES)
      return;
  }
  if (changes.empty())
    throw Error(L"无需恢复，现有文件已保留。");
  std::set<std::wstring, OrdinalLess> staged, dependencies;
  for (const auto& change : changes) {
    const auto name = change.target.filename().native();
    staged.insert(name);
    if (IsRecipe(name)) {
      FindDependencies(change.payload, name, dependencies);
    } else if (fs::file_size(change.payload) != 0) {
      Config config(change.payload, false);
    }
  }
  const auto preflight = [&] {
    CheckDependencies(callbacks, staged, dependencies);
  };
  preflight();
  const auto prompt =
      L"恢复并部署 " + std::to_wstring(changes.size()) +
      L" 个配置文件？输入服务会短暂进入维护模式。只恢复你信任的备份。";
  if (MessageBoxW(owner, prompt.c_str(), L"确认恢复",
                  MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
    return;
  ApplyChanges(callbacks, stage, changes, preflight);
  MessageBoxW(owner, L"配置已恢复并部署。备份和用户词库未被修改。",
              L"EndfieldIME", MB_OK | MB_ICONINFORMATION);
}

INT_PTR CALLBACK CenterProc(HWND dialog,
                            UINT message,
                            WPARAM wparam,
                            LPARAM lparam) {
  const auto* callbacks = reinterpret_cast<const ManagementCenterCallbacks*>(
      GetWindowLongPtrW(dialog, DWLP_USER));
  if (message == WM_INITDIALOG) {
    SetWindowLongPtrW(dialog, DWLP_USER, lparam);
    SetWindowTextW(dialog, L"EndfieldIME 管理中心");
    Control(dialog, L"STATIC", L"// SCHEMAS\n输入方案", 0, -1, 12, 10, 274, 22);
    Control(dialog, L"BUTTON", L"导入方案文件夹", WS_TABSTOP, kImportFolder, 12,
            35, 126, 20);
    Control(dialog, L"BUTTON", L"导入单个 YAML", WS_TABSTOP, kImportFile, 150,
            35, 126, 20);
    Control(dialog, L"STATIC", L"", SS_ETCHEDHORZ, -1, 12, 63, 264, 1);
    Control(dialog, L"STATIC", L"// BACKUP\n词典与配置备份", 0, -1, 12, 70, 274,
            22);
    Control(dialog, L"BUTTON", L"导出配置备份", WS_TABSTOP, kExport, 12, 95,
            126, 20);
    Control(dialog, L"BUTTON", L"从备份恢复配置", WS_TABSTOP, kRestore, 150, 95,
            126, 20);
    Control(dialog, L"BUTTON", L"用户词典管理", WS_TABSTOP, kDictionary, 12,
            120, 126, 20);
    Control(dialog, L"STATIC", L"词条导入、导出与快照", 0, -1, 150, 125, 126,
            14);
    Control(dialog, L"STATIC", L"", SS_ETCHEDHORZ, -1, 12, 147, 264, 1);
    Control(dialog, L"STATIC", L"// SETTINGS\n外观与设置", 0, -1, 12, 154, 274,
            22);
    Control(dialog, L"BUTTON", L"候选窗外观", WS_TABSTOP, kAppearance, 12, 179,
            126, 20);
    Control(dialog, L"BUTTON", L"经典设置", WS_TABSTOP, kClassic, 150, 179, 126,
            20);
    Control(dialog, L"BUTTON", L"关闭", WS_TABSTOP | BS_DEFPUSHBUTTON, IDCANCEL,
            218, 211, 58, 17);
    CenterDialog(dialog);
    return TRUE;
  }
  if (message != WM_COMMAND || !callbacks)
    return FALSE;
  try {
    const auto run = [](const std::function<int()>& action) {
      if (!action || action() != 0)
        throw Error(L"该操作未完成。");
    };
    switch (LOWORD(wparam)) {
      case kImportFolder:
        ImportRecipes(dialog, *callbacks, true);
        break;
      case kImportFile:
        ImportRecipes(dialog, *callbacks, false);
        break;
      case kExport:
        ExportBackup(dialog, *callbacks);
        break;
      case kRestore:
        RestoreBackup(dialog, *callbacks);
        break;
      case kDictionary:
        run(callbacks->open_dictionary_manager);
        break;
      case kAppearance:
        run(callbacks->open_appearance);
        break;
      case kClassic:
        run(callbacks->open_classic_settings);
        break;
      case IDCANCEL:
        EndDialog(dialog, IDOK);
        break;
      default:
        return FALSE;
    }
  } catch (const Error& error) {
    // Owned native message boxes retain focus/navigation and system contrast.
    MessageBoxW(dialog, error.what(), L"EndfieldIME", MB_OK | MB_ICONWARNING);
  } catch (const fs::filesystem_error& error) {
    const auto msg = L"文件操作失败：\n" + error.path1().wstring();
    MessageBoxW(dialog, msg.c_str(), L"EndfieldIME", MB_OK | MB_ICONWARNING);
  } catch (...) {
    MessageBoxW(dialog, L"操作失败，没有报告成功。", L"EndfieldIME",
                MB_OK | MB_ICONWARNING);
  }
  return TRUE;
}

}  // namespace

INT_PTR ShowManagementCenter(HWND owner,
                             const ManagementCenterCallbacks& callbacks) {
  return ShowDialog(owner, 288, 238, CenterProc,
                    reinterpret_cast<LPARAM>(&callbacks));
}

}  // namespace weasel::deployer
