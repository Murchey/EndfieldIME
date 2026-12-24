#include "stdafx.h"
#include "ManagementService.h"

#include <bcrypt.h>
#include <shobjidl.h>
#pragma warning(disable : 4005)
#include <rime_api.h>
#include <rime_levers_api.h>
#pragma warning(default : 4005)

#include <WeaselUtility.h>
#include <WeaselStyleColor.h>
#include <EndfieldPageSize.h>
#include "ZipArchive.h"
#include "UIStyleSettings.h"
#include "resource.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <fstream>
#include <initializer_list>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace weasel::deployer {
namespace {

namespace fs = std::filesystem;

thread_local std::vector<std::shared_ptr<DeployStageReporter>>
    g_deploy_stage_reporters;

}  // namespace

void ReportDeployStage(DeployStage stage) {
  if (g_deploy_stage_reporters.empty())
    return;
  // Keep the reporter alive while calling it: a reporter may destroy its own
  // scope indirectly through nested work.
  const auto reporter = g_deploy_stage_reporters.back();
  if (!reporter || !*reporter)
    return;
  try {
    (*reporter)(stage);
  } catch (...) {
    // A progress view must never be able to abort a deployment.
  }
}

DeployStageScope::DeployStageScope(DeployStageReporter reporter)
    : reporter_(
          std::make_shared<DeployStageReporter>(std::move(reporter))) {
  g_deploy_stage_reporters.push_back(reporter_);
}

DeployStageScope::~DeployStageScope() {
  auto& stack = g_deploy_stage_reporters;
  for (auto it = stack.begin(); it != stack.end(); ++it) {
    if (*it == reporter_) {
      stack.erase(it);
      break;
    }
  }
}

namespace {

namespace fs = std::filesystem;

constexpr wchar_t kManifest[] = L"Endfield-backup.tsv";
constexpr char kVersion[] = "ENDFIELD-BACKUP\t1";
constexpr size_t kMaxFiles = 1024;
constexpr uintmax_t kYamlLimit = 1024 * 1024;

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

// Imported packages may keep dictionaries, Lua scripts and OpenCC data in
// subdirectories. Validate every component instead of rejecting '/' outright,
// so "cn_dicts/base.dict.yaml" is a legal relative path while "..\escape" is
// still refused.
bool SafeRelativeName(const std::wstring& value,
                      std::wstring* normalized = nullptr) {
  if (value.empty() || value.size() > 1024 || value.front() == L'/' ||
      value.front() == L'\\')
    return false;
  std::wstring result;
  size_t begin = 0;
  for (;;) {
    const size_t end = value.find_first_of(L"/\\", begin);
    const size_t stop = end == std::wstring::npos ? value.size() : end;
    const std::wstring part = value.substr(begin, stop - begin);
    if (!SafeName(part))
      return false;
    if (!result.empty())
      result += L'/';
    result += part;
    if (end == std::wstring::npos)
      break;
    begin = end + 1;
    if (begin >= value.size())
      return false;
  }
  if (normalized)
    *normalized = result;
  return true;
}

bool IsRecipePath(const std::wstring& name) {
  std::wstring normalized;
  return SafeRelativeName(name, &normalized) &&
         (EndsWith(normalized, L".schema.yaml") ||
          EndsWith(normalized, L".dict.yaml"));
}

bool IsBackupName(const std::wstring& name) {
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

// Exists check for relative package paths. A missing parent just means the
// target file is absent; an existing parent that is not a real directory (for
// example a reparse point) must be reported instead of silently skipped.
bool ExistingRelativeFile(const fs::path& root, const std::wstring& relative) {
  std::wstring normalized;
  if (!SafeRelativeName(relative, &normalized))
    throw Error(L"不支持的相对路径：\n" + relative);
  const fs::path rel(normalized);
  fs::path current = root;
  for (auto it = rel.begin(); it != rel.end(); ++it) {
    current /= *it;
    const bool last = std::next(it) == rel.end();
    const DWORD attrs = Attributes(current);
    if (attrs == INVALID_FILE_ATTRIBUTES)
      return false;
    if (last) {
      if (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
                   FILE_ATTRIBUTE_DEVICE))
        throw Error(L"路径不是普通文件：\n" + current.wstring());
      return true;
    }
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
      throw Error(L"路径包含链接或不是目录：\n" + current.wstring());
  }
  return false;
}

void EnsureTargetParents(const fs::path& root, const fs::path& target,
                         std::vector<fs::path>* created) {
  const fs::path rel = target.lexically_relative(root);
  if (rel.empty() || rel == target ||
      rel.lexically_normal().native().rfind(L"..", 0) == 0)
    throw Error(L"目标路径不在数据目录内：\n" + target.wstring());
  fs::path current = root;
  for (auto it = rel.begin(); it != rel.end(); ++it) {
    if (std::next(it) == rel.end())
      break;
    current /= *it;
    const DWORD attrs = Attributes(current);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
      if (!CreateDirectoryW(current.c_str(), nullptr))
        throw Error(L"无法创建目录：\n" + current.wstring());
      if (created)
        created->push_back(current);
      continue;
    }
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
      throw Error(L"目录路径被文件或链接占用：\n" + current.wstring());
  }
}

void RemoveCreatedDirectories(const std::vector<fs::path>& created) {
  for (auto it = created.rbegin(); it != created.rend(); ++it) {
    // Only empty directories can be removed; a directory that still holds a
    // file after a failed rollback is intentionally left for the user.
    RemoveDirectoryW(it->c_str());
  }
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
  std::uintmax_t size = 0;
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
    entries.push_back({name, {}, fs::file_size(item.path())});
    if (entries.size() > kMaxFiles)
      throw Error(L"支持的文件超过 1024 个，请先整理目录。");
  }
  std::sort(entries.begin(), entries.end(),
            [](const FileEntry& a, const FileEntry& b) {
              return OrdinalLess{}(a.name, b.name);
            });
  return entries;
}

struct ImportEntry {
  std::wstring name;  // normalized, '/'-separated path relative to package root
  fs::path source;
  std::uintmax_t size = 0;
};

bool IsIgnoredPackageDirectory(const std::wstring& name) {
  static const std::set<std::wstring, OrdinalLess> ignored = {
      L"build", L"custom", L"logs", L"node_modules", L"plum", L"sync"};
  return name.front() == L'.' || ignored.count(name) != 0;
}

bool IsReservedPackageYaml(const std::wstring& name) {
  static const std::set<std::wstring, OrdinalLess> reserved = {
      L"default.yaml", L"installation.yaml", L"key_bindings.yaml",
      L"squirrel.yaml", L"user.yaml", L"weasel.yaml"};
  return reserved.count(name) != 0 || EndsWith(name, L".custom.yaml");
}

bool IsImportablePackageFile(const std::wstring& relative) {
  std::wstring normalized;
  if (!SafeRelativeName(relative, &normalized))
    return false;
  const auto name = fs::path(normalized).filename().native();
  if (IsRecipePath(normalized))
    return true;
  if (EndsWith(name, L".yaml") || EndsWith(name, L".yml"))
    return !IsReservedPackageYaml(name);
  if (EndsWith(name, L".txt") || EndsWith(name, L".lua") ||
      EndsWith(name, L".json") || EndsWith(name, L".gram") ||
      EndsWith(name, L".ocd2") || EndsWith(name, L".db"))
    return true;
  return false;
}

// Walks a whole profile folder, not just its top level. Rime schemes routinely
// keep import_tables under cn_dicts/, Lua under lua/ and OpenCC data under
// opencc/; importing only the top-level YAML made otherwise valid packages
// fail dependency checks. Executables, scripts outside Lua, images, README and
// user overrides are deliberately excluded.
std::vector<ImportEntry> EnumeratePackage(const fs::path& root) {
  CheckDirectory(root);
  std::vector<ImportEntry> entries;
  std::set<std::wstring, OrdinalLess> names;
  std::function<void(const fs::path&, const std::wstring&)> visit =
      [&](const fs::path& directory, const std::wstring& prefix) {
        for (const auto& item : fs::directory_iterator(directory)) {
          const auto name = item.path().filename().native();
          const DWORD attrs = Attributes(item.path());
          if (attrs == INVALID_FILE_ATTRIBUTES)
            throw Error(L"无法读取目录项：\n" + item.path().wstring());
          if (attrs & FILE_ATTRIBUTE_REPARSE_POINT)
            throw Error(L"方案文件夹包含链接或重解析点：\n" +
                        item.path().wstring());
          if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
            if (!IsIgnoredPackageDirectory(name))
              visit(item.path(), prefix + name + L"/");
            continue;
          }
          if (attrs & FILE_ATTRIBUTE_DEVICE)
            continue;
          const auto relative = prefix + name;
          if (!IsImportablePackageFile(relative))
            continue;
          std::wstring normalized;
          if (!SafeRelativeName(relative, &normalized))
            throw Error(L"方案文件夹包含不支持的路径：\n" + relative);
          if (!names.insert(normalized).second)
            throw Error(L"方案文件夹包含大小写冲突的文件名：\n" +
                        normalized);
          entries.push_back({normalized, item.path(),
                             fs::file_size(item.path())});
          if (entries.size() > kMaxFiles)
            throw Error(L"支持的文件超过 1024 个，请先整理目录。");
        }
      };
  visit(root, L"");
  std::sort(entries.begin(), entries.end(),
            [](const ImportEntry& a, const ImportEntry& b) {
              return OrdinalLess{}(a.name, b.name);
            });
  return entries;
}

fs::path PickPath(HWND owner,
                  const wchar_t* title,
                  bool folder,
                  const wchar_t* pattern,
                  const wchar_t* label,
                  const wchar_t* default_name,
                  bool save) {
  CComPtr<IFileDialog> dialog;
  if (save) {
    if (FAILED(dialog.CoCreateInstance(CLSID_FileSaveDialog)))
      throw Error(L"无法打开系统文件选择器。");
  } else if (FAILED(dialog.CoCreateInstance(CLSID_FileOpenDialog))) {
    throw Error(L"无法打开系统文件选择器。");
  }
  DWORD options = 0;
  dialog->GetOptions(&options);
  dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                     FOS_NODEREFERENCELINKS |
                     (save ? FOS_OVERWRITEPROMPT
                           : (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST)));
  if (!folder && pattern) {
    const COMDLG_FILTERSPEC type{label ? label : L"支持的文件", pattern};
    dialog->SetFileTypes(1, &type);
  }
  if (default_name && *default_name)
    dialog->SetFileName(default_name);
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
  fs::path path(raw);
  CoTaskMemFree(raw);
  if (save && !path.extension().empty() == false && default_name) {
    const fs::path default_path(default_name);
    if (!default_path.extension().empty())
      path += default_path.extension();
  }
  return path;
}

std::string ReadBounded(const fs::path& path, uintmax_t limit, bool prefix) {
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
  std::wstring normalized;
  if (!SafeRelativeName(name, &normalized))
    throw Error(L"不支持的相对路径：\n" + name);
  const fs::path relative(normalized);
  const auto leaf = relative.filename().native();
  (void)leaf;
  const bool dict = EndsWith(leaf, L".dict.yaml");
  const std::wstring extension = dict ? L".dict.yaml" : L".schema.yaml";
  Config config(origin, dict);
  // Popular packages use YAML names that differ from their file names (for
  // example cn_dicts_cell/industry_product.dict.yaml whose name is
  // alibaba_product). The import tables are the source of truth, so the
  // filename is not required to repeat that name.
  const auto add = [&](const std::wstring& id, const wchar_t* suffix) {
    if (id.empty())
      return;
    std::wstring dependency;
    if (!SafeRelativeName(id + suffix, &dependency) ||
        !IsRecipePath(dependency))
      throw Error(L"依赖名不受支持：\n" + id + suffix);
    if (!Same(dependency, normalized))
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

void ApplyChanges(const ManagementCenterCallbacks& callbacks,
                  StagingDir& stage,
                  std::vector<Change>& changes,
                  const std::function<void()>& preflight) {
  if (!callbacks.run_maintenance)
    throw Error(L"此入口没有部署和维护功能。");
  std::vector<fs::path> created_dirs;
  const auto operation = [&]() -> int {
    if (preflight)
      preflight();
    for (const auto& change : changes) {
      EnsureTargetParents(callbacks.user_data_dir, change.target,
                          &created_dirs);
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
    if (!failed)
      RemoveCreatedDirectories(created_dirs);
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
    if (staged.count(name) ||
        ExistingRelativeFile(callbacks.user_data_dir, name) ||
        (!callbacks.shared_data_dir.empty() &&
         ExistingRelativeFile(callbacks.shared_data_dir, name)))
      continue;
    missing.insert(name);
  }
  if (!missing.empty())
    throw Error(L"缺少下列方案或词典依赖，现有设置未修改：" + Summary(missing));
}

bool IsZipFile(const std::wstring& name) {
  return SafeName(name) && EndsWith(name, L".zip");
}

// Packages downloaded from Rime release pages usually wrap the profile in one
// top-level directory. When every file shares that single directory and no
// schema sits at the root, the directory becomes the package root so Rime finds
// the schemas where it expects them. Returns the root to use.
fs::path UnwrapPackageRoot(const fs::path& root,
                           std::vector<ImportEntry>* selected) {
  bool has_top_level_schema = false;
  bool has_schema = false;
  std::wstring schema_dir;
  bool schema_dir_same = true;
  for (const auto& entry : *selected) {
    if (!EndsWith(entry.name, L".schema.yaml"))
      continue;
    has_schema = true;
    const auto slash = entry.name.find_last_of(L'/');
    const auto parent =
        slash == std::wstring::npos ? L"" : entry.name.substr(0, slash);
    if (parent.empty())
      has_top_level_schema = true;
    if (schema_dir_same && (schema_dir.empty() || schema_dir == parent)) {
      schema_dir = parent;
      continue;
    }
    schema_dir_same = false;
  }
  if (!has_schema || has_top_level_schema || !schema_dir_same || schema_dir.empty())
    return root;
  const auto prefix = schema_dir + L"/";
  const bool all_inside =
      std::all_of(selected->begin(), selected->end(),
                  [&](const ImportEntry& entry) {
                    return entry.name.size() > prefix.size() &&
                           entry.name.compare(0, prefix.size(), prefix) == 0;
                  });
  if (!all_inside)
    return root;
  std::vector<ImportEntry> unwrapped;
  unwrapped.reserve(selected->size());
  for (const auto& entry : *selected) {
    const auto rest = entry.name.substr(prefix.size());
    unwrapped.push_back(
        {rest, root / fs::path(schema_dir) / fs::path(rest), entry.size});
  }
  *selected = std::move(unwrapped);
  return root / fs::path(schema_dir);
}

// Extracts a downloaded .zip scheme package into |stage_root| and returns the
// files the ordinary import transaction may consider. The archive is treated as
// untrusted input: member names are validated, only the file types the folder
// import already accepts are written, and everything else is skipped rather
// than reported as an error, so a README or screenshot never blocks a package.
std::vector<ImportEntry> ExtractPackageArchive(const fs::path& archive,
                                               const fs::path& stage_root,
                                               fs::path* root) {
  ZipArchive zip;
  std::wstring zip_error;
  if (!zip.Open(archive, &zip_error))
    throw Error(zip_error);
  CheckDirectory(stage_root);
  std::vector<ImportEntry> entries;
  for (std::size_t index = 0; index < zip.entries().size(); ++index) {
    const auto& entry = zip.entries()[index];
    std::wstring normalized;
    if (!SafeRelativeName(entry.name, &normalized)) {
      // A member the file policy can never accept is dropped before it can
      // reach the disk; the remaining package stays importable.
      continue;
    }
    std::wstring filtered;
    bool skip = false;
    std::size_t begin = 0;
    for (;;) {
      const auto end = normalized.find(L'/', begin);
      const auto stop = end == std::wstring::npos ? normalized.size() : end;
      const auto part = normalized.substr(begin, stop - begin);
      if (end != std::wstring::npos && IsIgnoredPackageDirectory(part)) {
        skip = true;
        break;
      }
      if (!filtered.empty())
        filtered += L'/';
      filtered += part;
      if (end == std::wstring::npos)
        break;
      begin = end + 1;
    }
    if (skip || !IsImportablePackageFile(filtered))
      continue;
    if (entries.size() >= kMaxFiles)
      throw Error(L"压缩包内可导入的文件超过 1024 个，请先整理方案包。");
    const auto destination = stage_root / fs::path(filtered);
    std::error_code failure;
    fs::create_directories(destination.parent_path(), failure);
    if (failure)
      throw Error(L"无法创建方案包目录：\n" + destination.parent_path().wstring());
    std::vector<char> data;
    std::wstring error;
    if (!zip.Extract(index, &data, &error))
      throw Error(error);
    std::ofstream out(destination, std::ios::binary | std::ios::trunc);
    if (!out)
      throw Error(L"无法写入方案包文件：\n" + destination.wstring());
    if (!data.empty())
      out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    if (!out)
      throw Error(L"无法保存方案包文件：\n" + destination.wstring());
    entries.push_back({filtered, destination, data.size()});
  }
  std::sort(entries.begin(), entries.end(),
            [](const ImportEntry& a, const ImportEntry& b) {
              return OrdinalLess{}(a.name, b.name);
            });
  if (entries.empty())
    throw Error(L"压缩包里没有可导入的 Rime 方案文件（.schema.yaml、词典或配套数据）。");
  if (!std::any_of(entries.begin(), entries.end(), [](const ImportEntry& entry) {
        return EndsWith(entry.name, L".schema.yaml");
      }))
    throw Error(L"压缩包里没有 Rime 方案定义（.schema.yaml），请确认下载的是方案包。");
  *root = UnwrapPackageRoot(stage_root, &entries);
  return entries;
}

void ImportRecipesAtPathImpl(const ManagementCenterCallbacks& callbacks,
                             HWND owner,
                             const fs::path& source,
                             bool folder,
                             bool confirm,
                             std::wstring* status) {
  if (source.empty()) {
    if (status)
      *status = L"已取消导入。";
    return;
  }
  const auto single = source.filename().native();
  if (!folder && !IsRecipe(single) && !IsZipFile(single))
    throw Error(L"请选择普通的方案或词典 YAML，或 .zip 方案压缩包。");
  fs::path root = (folder || IsZipFile(single)) ? source : source.parent_path();
  CheckDirectory(callbacks.user_data_dir);
  // A .zip package is extracted into its own staging directory, so the
  // archive becomes an ordinary folder package before any conflict check or
  // confirmation runs. Nothing from the archive reaches the user data
  // directory until ApplyChanges moves the staged payloads, and the staging
  // directory is always removed on the way out.
  std::unique_ptr<StagingDir> extracted;
  std::vector<ImportEntry> selected;
  if (folder) {
    selected = EnumeratePackage(root);
    root = UnwrapPackageRoot(root, &selected);
    if (selected.empty() ||
        !std::any_of(selected.begin(), selected.end(),
                     [](const ImportEntry& entry) {
                       return EndsWith(entry.name, L".schema.yaml");
                     }))
      throw Error(L"所选文件夹没有可导入的 Rime 方案（.schema.yaml）。请选择包含 .schema.yaml 的文件夹，或直接导入 .zip 方案压缩包。");
  } else if (IsZipFile(single)) {
    if (!CheckFile(source))
      throw Error(L"所选压缩包不存在。");
    extracted = std::make_unique<StagingDir>(callbacks.user_data_dir,
                                             L"endfield-package-");
    selected = ExtractPackageArchive(source, extracted->path, &root);
  } else {
    if (!CheckFile(source))
      throw Error(L"所选文件不存在。");
    selected.push_back({single, source, fs::file_size(source)});
  }
  if (selected.empty())
    throw Error(L"所选位置没有可导入的方案或词典 YAML。");
  StagingDir stage(callbacks.user_data_dir, L"endfield-transaction-");
  std::vector<Change> changes;
  std::set<std::wstring, OrdinalLess> staged, conflicts, installed,
      replaces;
  for (const auto& entry : selected) {
    const auto payload =
        stage.path / (std::to_wstring(changes.size()) + L".new");
    const auto target = callbacks.user_data_dir / fs::path(entry.name);
    const bool user_exists = ExistingRelativeFile(callbacks.user_data_dir,
                                                  entry.name);
    const auto shared = callbacks.shared_data_dir / fs::path(entry.name);
    const bool shared_exists =
        !callbacks.shared_data_dir.empty() &&
        ExistingRelativeFile(callbacks.shared_data_dir, entry.name);
    if (user_exists && Sha256(entry.source) != Sha256(target)) {
      // Never rewrite a file the user already owns; only identical content is
      // considered already installed.
      conflicts.insert(entry.name);
      continue;
    }
    if (user_exists) {
      installed.insert(entry.name);
      continue;
    }
    if (shared_exists) {
      if (Sha256(entry.source) == Sha256(shared)) {
        installed.insert(entry.name);
        continue;
      }
      // A shared-only file is shadowed by an identical path in the user data
      // directory. The shared distribution is never modified, so the built-in
      // schemes keep their own bytes on disk.
      CopyBytes(entry.source, payload);
      staged.insert(entry.name);
      replaces.insert(entry.name);
      changes.push_back({target, payload, {}, Sha256(payload), {}});
      continue;
    }
    CopyBytes(entry.source, payload);
    staged.insert(entry.name);
    changes.push_back({target, payload, {}, Sha256(payload), {}});
  }
  if (!conflicts.empty())
    throw Error(L"同名文件内容不同，本次没有导入任何文件：" +
                Summary(conflicts));
  // Missing dependencies are deliberately not fatal here: Rime only compiles
  // the schemas on the active selection, and a package can ship auxiliary
  // schemes whose optional dependencies are not bundled. Selecting one of
  // those schemes later fails loudly and keeps the current selection.
  const auto preflight = [] {};
  if (changes.empty())
    throw Error(L"所选文件已存在且内容相同，无需导入。");
  std::wstring text =
      IsZipFile(single)
          ? L"已从压缩包解出以下新文件（保持目录结构），不覆盖已有设置、不改变默认方案："
          : L"只导入以下新文件（保持目录结构），不覆盖已有设置、不改变默认方案：";
  text += Summary(staged);
  if (!replaces.empty())
    text += L"\n\n以下文件与内置资源同名，将在用户数据目录使用你导入的版本，"
            L"内置文件保持不变：" + Summary(replaces);
  if (!installed.empty())
    text += L"\n\n以下文件已存在且内容相同，将保留：" + Summary(installed);
  text +=
      L"\n\n保持目录结构导入；不会覆盖用户数据，只导入你信任的方案。";
  if (confirm &&
      MessageBoxW(owner, text.c_str(), L"确认导入方案",
                  MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) {
    if (status)
      *status = L"已取消导入。";
    return;
  }
  ApplyChanges(callbacks, stage, changes, preflight);
  if (status) {
    *status = L"已导入并部署 " + std::to_wstring(staged.size()) + L" 个文件。";
  }
}

std::vector<FileEntry> ReadManifest(const fs::path& path) {
  if (!Same(path.filename().native(), kManifest))
    throw Error(L"请选择 Endfield-backup.tsv。");
  const auto text = ReadBounded(path, kYamlLimit, false);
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
    entries.push_back({name, hash, 0});
    if (entries.size() > kMaxFiles)
      throw Error(L"备份清单文件过多。");
    begin = end + 1;
  }
  return entries;
}

struct FileSnapshot {
  fs::path path;
  bool existed = false;
  std::vector<char> data;

  void Capture(const fs::path& target) {
    path = target;
    std::ifstream in(path, std::ios::binary);
    if (!in)
      return;
    existed = true;
    data.assign(std::istreambuf_iterator<char>(in),
                std::istreambuf_iterator<char>());
  }

  bool Restore() const {
    if (!existed)
      return !CheckFile(path) || DeleteFileW(path.c_str());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
      return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    return !!out;
  }
};

class SwitcherSettings {
 public:
  SwitcherSettings() {
    api_ = reinterpret_cast<RimeLeversApi*>(
        rime_get_api()->find_module("levers")->get_api());
    if (!api_)
      throw Error(L"当前 Rime 版本不支持方案设置。");
    settings_ = api_->switcher_settings_init();
    if (!settings_)
      throw Error(L"无法加载输入方案设置。");
    if (!api_->load_settings(reinterpret_cast<RimeCustomSettings*>(settings_))) {
      api_->custom_settings_destroy(reinterpret_cast<RimeCustomSettings*>(settings_));
      settings_ = nullptr;
      throw Error(L"无法读取输入方案设置。");
    }
  }
  ~SwitcherSettings() {
    if (settings_)
      api_->custom_settings_destroy(
          reinterpret_cast<RimeCustomSettings*>(settings_));
  }
  SwitcherSettings(const SwitcherSettings&) = delete;
  SwitcherSettings& operator=(const SwitcherSettings&) = delete;
  RimeLeversApi* api() const { return api_; }
  RimeSwitcherSettings* get() const { return settings_; }

 private:
  RimeLeversApi* api_ = nullptr;
  RimeSwitcherSettings* settings_ = nullptr;
};

class SchemaList {
 public:
  explicit SchemaList(RimeLeversApi* api) : api_(api) {}
  ~SchemaList() { Reset(); }
  SchemaList(const SchemaList&) = delete;
  SchemaList& operator=(const SchemaList&) = delete;
  bool Load(RimeSwitcherSettings* settings, bool selected) {
    Reset();
    const bool ok = selected ? api_->get_selected_schema_list(settings, &list_)
                             : api_->get_available_schema_list(settings, &list_);
    loaded_ = ok;
    return ok;
  }
  void Reset() {
    if (loaded_)
      api_->schema_list_destroy(&list_);
    list_ = {};
    loaded_ = false;
  }
  RimeSchemaList* get() { return &list_; }

 private:
  RimeLeversApi* api_;
  RimeSchemaList list_{};
  bool loaded_ = false;
};



int RunExclusive(const ManagementCenterCallbacks& callbacks,
                 const std::function<int()>& operation) {
  if (callbacks.run_exclusive)
    return callbacks.run_exclusive(operation);
  if (callbacks.run_maintenance)
    return callbacks.run_maintenance(operation, [] {});
  return 1;
}

bool SetError(std::wstring* error, const std::wstring& message) {
  if (error)
    *error = message;
  return false;
}

template <typename F>
bool Guard(std::wstring* error, F&& function) {
  try {
    return function();
  } catch (const Error& failure) {
    if (error)
      *error = failure.what();
  } catch (const fs::filesystem_error& failure) {
    if (error)
      *error = L"文件操作失败：\n" + failure.path1().wstring();
  } catch (const std::exception&) {
    if (error)
      *error = L"操作失败，没有报告成功。";
  } catch (...) {
    if (error)
      *error = L"操作失败，没有报告成功。";
  }
  return false;
}

// Auxiliary schemas exist only to be imported by real input schemes (English
// mixing and radical reverse lookup). They are dependencies, not input methods,
// so they are never offered as selectable schemes.
bool IsHelperSchema(const std::string& id) {
  static const char* const kHelpers[] = {"melt_eng", "radical_pinyin"};
  for (const char* helper : kHelpers) {
    if (id == helper)
      return true;
  }
  return false;
}

bool StartsWithPath(const std::wstring& path, const std::wstring& prefix) {
  if (prefix.empty() || path.size() < prefix.size())
    return false;
  return CompareStringOrdinal(path.c_str(), static_cast<int>(prefix.size()),
                              prefix.c_str(), static_cast<int>(prefix.size()),
                              TRUE) == CSTR_EQUAL;
}

// Reads a schema list from a YAML file without going through the patched
// configuration, so the shipped default list stays usable even when the user's
// patch still names schemas that no longer exist.
std::vector<std::string> SchemaIdsFromFile(
    const fs::path& file,
    std::initializer_list<const char*> keys) {
  std::vector<std::string> ids;
  std::error_code probe;
  if (!fs::is_regular_file(file, probe))
    return ids;
  const auto size = fs::file_size(file, probe);
  if (probe || size == 0)
    return ids;  // empty files mean "no explicit selection"
  Config config(file, false);
  for (const char* key : keys) {
    RimeConfigIterator iterator{};
    if (!config.api->config_begin_list(&iterator, &config.value, key))
      continue;
    std::vector<std::string> found;
    try {
      while (config.api->config_next(&iterator)) {
        if (!iterator.path)
          continue;
        std::wstring value;
        if (RIME_API_AVAILABLE(config.api, config_get_item)) {
          RimeConfig item{};
          if (config.api->config_get_item(&config.value, iterator.path,
                                          &item)) {
            if (const char* text =
                    config.api->config_get_cstring(&item, "schema"))
              value = Wide(text);
            config.api->config_close(&item);
          }
        }
        if (value.empty()) {
          if (const char* text = config.api->config_get_cstring(
                  &config.value, iterator.path))
            value = Wide(text);
        }
        if (!value.empty())
          found.push_back(Utf8(value));
      }
    } catch (...) {
      config.api->config_end(&iterator);
      throw;
    }
    config.api->config_end(&iterator);
    if (!found.empty()) {
      ids = std::move(found);
      break;
    }
  }
  return ids;
}

}  // namespace

bool LoadSchemas(std::vector<SchemaItem>* result, std::wstring* error) {
  if (!result)
    return SetError(error, L"没有可用的结果缓冲区。");
  result->clear();
  return Guard(error, [&] {
    SwitcherSettings settings;
    SchemaList available(settings.api());
    SchemaList selected(settings.api());
    if (!available.Load(settings.get(), false) ||
        !selected.Load(settings.get(), true))
      throw Error(L"无法枚举输入方案。");
    std::set<std::string> selected_ids;
    for (size_t i = 0; i < selected.get()->size; ++i) {
      if (const char* id = selected.get()->list[i].schema_id)
        selected_ids.insert(id);
    }
    const auto append = [&](size_t index) {
      RimeSchemaListItem& item = available.get()->list[index];
      auto* info = reinterpret_cast<RimeSchemaInfo*>(item.reserved);
      if (!info)
        return;
      SchemaItem schema;
      if (const char* id = settings.api()->get_schema_id(info))
        schema.id = id;
      if (schema.id.empty() || IsHelperSchema(schema.id))
        return;
      if (const char* name = settings.api()->get_schema_name(info))
        schema.name = Wide(name);
      if (const char* author = settings.api()->get_schema_author(info))
        schema.author = Wide(author);
      if (const char* description =
              settings.api()->get_schema_description(info))
        schema.description = Wide(description);
      if (const char* path = settings.api()->get_schema_file_path(info))
        schema.path = Wide(path);
      if (schema.name.empty())
        schema.name = Wide(item.name ? item.name : schema.id);
      schema.selected = selected_ids.count(schema.id) != 0;
      result->push_back(std::move(schema));
    };
    for (size_t i = 0; i < available.get()->size; ++i) {
      const char* id = available.get()->list[i].schema_id;
      if (id && selected_ids.count(id))
        append(i);
    }
    for (size_t i = 0; i < available.get()->size; ++i) {
      const char* id = available.get()->list[i].schema_id;
      if (!id || !selected_ids.count(id))
        append(i);
    }
    std::sort(result->begin(), result->end(),
              [](const SchemaItem& a, const SchemaItem& b) {
                if (a.selected != b.selected)
                  return a.selected;
                return a.name < b.name;
              });
    return true;
  });
}

bool ApplySchemas(const ManagementCenterCallbacks& callbacks,
                  const std::vector<std::string>& selected,
                  std::wstring* error) {
  if (selected.empty())
    return SetError(error, L"至少需要保留一个输入方案。");
  if (!callbacks.run_maintenance)
    return SetError(error, L"此入口没有部署和维护功能。");
  return Guard(error, [&] {
    FileSnapshot original;
    original.Capture(callbacks.user_data_dir / L"default.custom.yaml");
    const auto operation = [&]() -> int {
      ReportDeployStage(DeployStage::ApplyingSelection);
      SwitcherSettings settings;
      std::vector<const char*> ids;
      ids.reserve(selected.size());
      for (const auto& id : selected)
        ids.push_back(id.c_str());
      if (!settings.api()->select_schemas(settings.get(), ids.data(),
                                          static_cast<int>(ids.size())))
        return 1;
      return settings.api()->save_settings(
          reinterpret_cast<RimeCustomSettings*>(settings.get())) ? 0 : 1;
    };
    const auto rollback = [&]() {
      if (!original.Restore())
        throw std::runtime_error("could not restore schema selection");
    };
    if (callbacks.run_maintenance(operation, rollback) != 0)
      throw Error(L"方案未能应用，已尝试恢复原选择。");
    return true;
  });
}


bool ReconcileSchemaSelection(const ManagementCenterCallbacks& callbacks,
                              bool* applied,
                              std::wstring* status,
                              std::wstring* error) {
  if (applied)
    *applied = false;
  return Guard(error, [&] {
    std::vector<SchemaItem> schemas;
    std::wstring load_error;
    if (!LoadSchemas(&schemas, &load_error))
      throw Error(load_error.empty() ? L"无法读取输入方案列表。" : load_error);

    std::set<std::string> available;
    for (const auto& schema : schemas)
      available.insert(schema.id);
    if (available.empty()) {
      if (status)
        *status = L"当前没有可用的输入方案，未改写方案选择。";
      return true;
    }

    const std::vector<std::string> current = SchemaIdsFromFile(
        callbacks.user_data_dir / L"default.custom.yaml",
        {"patch/schema_list", "schema_list"});
    if (current.empty()) {
      if (status)
        *status = L"用户没有显式方案选择，沿用默认方案列表。";
      return true;
    }

    std::vector<std::string> keep;
    bool stale = false;
    for (const auto& id : current) {
      if (available.count(id))
        keep.push_back(id);
      else
        stale = true;
    }
    if (!stale) {
      if (status)
        *status = L"方案选择与当前可用方案一致，无需迁移。";
      return true;
    }

    const std::wstring shared = WeaselSharedDataPath();
    const auto find_schema = [&](const std::string& id) -> const SchemaItem* {
      for (const auto& schema : schemas) {
        if (schema.id == id)
          return &schema;
      }
      return nullptr;
    };
    const auto has_builtin = [&] {
      for (const auto& id : keep) {
        const SchemaItem* schema = find_schema(id);
        if (schema && StartsWithPath(schema->path, shared))
          return true;
      }
      return false;
    };
    const auto add = [&](const std::string& id) {
      if (available.count(id) &&
          std::find(keep.begin(), keep.end(), id) == keep.end())
        keep.push_back(id);
    };

    if (!has_builtin()) {
      // The previously selected built-in schemes are gone from this release.
      // Migrate to the bundled default list, then to any shipped built-in
      // scheme, while keeping surviving user-installed schemes.
      for (const auto& id : SchemaIdsFromFile(
               fs::path(shared) / L"default.yaml", {"schema_list"}))
        add(id);
      if (!has_builtin()) {
        for (const auto& schema : schemas) {
          if (StartsWithPath(schema.path, shared))
            add(schema.id);
        }
      }
    }
    if (keep.empty())
      keep.push_back(schemas.front().id);

    if (!ApplySchemas(callbacks, keep, error))
      return false;
    if (applied)
      *applied = true;
    if (status)
      *status = L"已将方案选择迁移到当前有效的 " +
                std::to_wstring(keep.size()) + L" 个方案。";
    return true;
  });
}

void PreselectDefaultSchemas(std::vector<SchemaItem>* schemas) {
  if (!schemas || schemas->empty())
    return;
  if (std::any_of(schemas->begin(), schemas->end(),
                  [](const SchemaItem& schema) { return schema.selected; }))
    return;
  try {
    std::set<std::string> available;
    for (const auto& schema : *schemas)
      available.insert(schema.id);
    std::set<std::string> chosen;
    for (const auto& id : SchemaIdsFromFile(
             fs::path(WeaselSharedDataPath()) / L"default.yaml",
             {"schema_list"})) {
      if (available.count(id))
        chosen.insert(id);
    }
    if (chosen.empty()) {
      const std::wstring shared = WeaselSharedDataPath();
      for (const auto& schema : *schemas) {
        if (StartsWithPath(schema.path, shared))
          chosen.insert(schema.id);
      }
    }
    if (chosen.empty())
      chosen.insert(schemas->front().id);
    for (auto& schema : *schemas)
      schema.selected = chosen.count(schema.id) != 0;
  } catch (...) {
    // Leave the list untouched; the user can still choose a scheme manually.
  }
}

bool LoadDictionaries(std::vector<DictionaryItem>* result,
                      std::wstring* snapshot_dir,
                      std::wstring* error) {
  if (!result)
    return SetError(error, L"没有可用的结果缓冲区。");
  result->clear();
  return Guard(error, [&] {
    auto* api = reinterpret_cast<RimeLeversApi*>(
        rime_get_api()->find_module("levers")->get_api());
    if (!api)
      throw Error(L"当前 Rime 版本不支持用户词典管理。");
    RimeUserDictIterator iterator{};
    if (!api->user_dict_iterator_init(&iterator))
      throw Error(L"无法枚举用户词典。");
    while (const char* name = api->next_user_dict(&iterator))
      result->push_back({u8tow(name)});
    api->user_dict_iterator_destroy(&iterator);
    if (snapshot_dir) {
      char dir[32767] = {};
      rime_get_api()->get_user_data_sync_dir(dir, _countof(dir));
      *snapshot_dir = u8tow(dir);
    }
    return true;
  });
}

bool BackupDictionary(const ManagementCenterCallbacks& callbacks,
                      const std::wstring& name,
                      std::wstring* snapshot_path,
                      std::wstring* error) {
  return Guard(error, [&] {
    auto* api = reinterpret_cast<RimeLeversApi*>(
        rime_get_api()->find_module("levers")->get_api());
    if (!api)
      throw Error(L"当前 Rime 版本不支持用户词典管理。");
    auto* rime = rime_get_api();
    const auto id = Utf8(name);
    fs::path folder;
    const int result = RunExclusive(callbacks, [&] {
      if (RIME_API_AVAILABLE(rime, run_task) && !rime->run_task("installation_update"))
        return 1;
      char utf8_dir[32767] = {};
      rime->get_user_data_sync_dir(utf8_dir, _countof(utf8_dir));
      if (!utf8_dir[0])
        throw Error(L"无法确定词典快照目录。");
      folder = fs::path(u8tow(utf8_dir));
      fs::create_directories(folder);
      return api->backup_user_dict(id.c_str()) ? 0 : 1;
    });
    if (result != 0)
      throw Error(L"无法备份用户词典：" + name);
    const fs::path snapshot = folder / (name + L".userdb.txt");
    if (!CheckFile(snapshot))
      throw Error(L"词典快照未生成：" + snapshot.wstring());
    if (snapshot_path)
      *snapshot_path = snapshot.wstring();
    return true;
  });
}

bool RestoreDictionary(const ManagementCenterCallbacks& callbacks,
                       const std::wstring& snapshot_path,
                       std::wstring* error) {
  return Guard(error, [&] {
    auto* api = reinterpret_cast<RimeLeversApi*>(
        rime_get_api()->find_module("levers")->get_api());
    if (!api)
      throw Error(L"当前 Rime 版本不支持用户词典管理。");
    const fs::path path(snapshot_path);
    if (!CheckFile(path))
      throw Error(L"所选快照不存在。");
    const std::string utf8 = Utf8(path.wstring());
    const int result = RunExclusive(callbacks, [&] {
      return api->restore_user_dict(utf8.c_str()) ? 0 : 1;
    });
    if (result != 0)
      throw Error(L"无法恢复用户词典快照。");
    return true;
  });
}

bool ExportDictionary(const ManagementCenterCallbacks& callbacks,
                      const std::wstring& name,
                      const fs::path& text_file,
                      int* count,
                      std::wstring* error) {
  return Guard(error, [&] {
    auto* api = reinterpret_cast<RimeLeversApi*>(
        rime_get_api()->find_module("levers")->get_api());
    if (!api)
      throw Error(L"当前 Rime 版本不支持用户词典管理。");
    const std::string id = Utf8(name);
    const std::string path = Utf8(text_file.wstring());
    int exported = -1;
    const int result = RunExclusive(callbacks, [&] {
      exported = api->export_user_dict(id.c_str(), path.c_str());
      return exported >= 0 ? 0 : 1;
    });
    if (result != 0 || exported < 0)
      throw Error(L"无法导出用户词典。");
    if (!CheckFile(text_file))
      throw Error(L"导出文件未生成。");
    if (count)
      *count = exported;
    return true;
  });
}

bool ImportDictionary(const ManagementCenterCallbacks& callbacks,
                      const std::wstring& name,
                      const fs::path& text_file,
                      int* count,
                      std::wstring* error) {
  return Guard(error, [&] {
    auto* api = reinterpret_cast<RimeLeversApi*>(
        rime_get_api()->find_module("levers")->get_api());
    if (!api)
      throw Error(L"当前 Rime 版本不支持用户词典管理。");
    if (!CheckFile(text_file))
      throw Error(L"所选词条文件不存在。");
    const std::string id = Utf8(name);
    const std::string path = Utf8(text_file.wstring());
    int imported = -1;
    const int result = RunExclusive(callbacks, [&] {
      imported = api->import_user_dict(id.c_str(), path.c_str());
      return imported >= 0 ? 0 : 1;
    });
    if (result != 0 || imported < 0)
      throw Error(L"无法导入用户词典。");
    if (count)
      *count = imported;
    return true;
  });
}

bool ListBackupFiles(const ManagementCenterCallbacks& callbacks,
                     std::vector<BackupFileItem>* result,
                     std::wstring* error) {
  if (!result)
    return SetError(error, L"没有可用的结果缓冲区。");
  result->clear();
  return Guard(error, [&] {
    for (const auto& entry : Enumerate(callbacks.user_data_dir, IsBackupName))
      result->push_back({entry.name, entry.size});
    return true;
  });
}

bool CreateBackup(const ManagementCenterCallbacks& callbacks,
                  const std::vector<std::wstring>& names,
                  const fs::path& parent,
                  fs::path* created,
                  std::wstring* error) {
  if (names.empty())
    return SetError(error, L"请至少选择一个文件。");
  return Guard(error, [&] {
    CheckDirectory(parent);
    for (auto at = parent; !at.empty(); at = at.parent_path()) {
      if (Same(at.native(), callbacks.user_data_dir.native()))
        throw Error(L"请将备份存放到 Rime 用户目录之外。");
      if (at == at.root_path())
        break;
    }
    std::set<std::wstring, OrdinalLess> wanted;
    for (const auto& name : names) {
      if (!IsBackupName(name))
        throw Error(L"不支持备份此文件：\n" + name);
      if (!wanted.insert(name).second)
        throw Error(L"备份列表包含重复文件。");
      if (!CheckFile(callbacks.user_data_dir / name))
        throw Error(L"文件已不存在，请刷新列表：\n" + name);
    }
    StagingDir stage(parent, L"endfield-backup-staging-");
    std::ofstream manifest(stage.path / kManifest, std::ios::binary);
    if (!manifest)
      throw Error(L"无法写入备份清单。");
    manifest << kVersion << '\n';
    for (const auto& name : names) {
      const auto target = stage.path / name;
      CopyBytes(callbacks.user_data_dir / name, target);
      manifest << Sha256(target) << '\t' << Utf8(name) << '\n';
    }
    manifest.close();
    if (!manifest)
      throw Error(L"备份清单写入失败。");
    const auto final_dir = parent / (L"Endfield-backup-" + UniqueName());
    if (!MoveFileExW(stage.path.c_str(), final_dir.c_str(),
                     MOVEFILE_WRITE_THROUGH))
      throw Error(L"无法发布备份目录。现有备份未修改。");
    if (created)
      *created = final_dir;
    return true;
  });
}

bool ReadBackupManifest(const fs::path& manifest,
                        std::vector<BackupManifestItem>* result,
                        std::wstring* error) {
  if (!result)
    return SetError(error, L"没有可用的结果缓冲区。");
  result->clear();
  return Guard(error, [&] {
    for (const auto& entry : ReadManifest(manifest))
      result->push_back({entry.name, 0, entry.checksum});
    return true;
  });
}

bool RestoreBackup(const ManagementCenterCallbacks& callbacks,
                   HWND owner,
                   const fs::path& manifest,
                   const std::vector<std::wstring>& names,
                   std::wstring* status,
                   std::wstring* error) {
  if (names.empty())
    return SetError(error, L"请至少选择一个文件。");
  return Guard(error, [&] {
    const auto all = ReadManifest(manifest);
    std::set<std::wstring, OrdinalLess> wanted(names.begin(), names.end());
    std::vector<FileEntry> entries;
    for (const auto& entry : all) {
      if (wanted.count(entry.name))
        entries.push_back(entry);
    }
    if (entries.size() != wanted.size())
      throw Error(L"清单中缺少所选文件。");
    StagingDir stage(callbacks.user_data_dir, L"endfield-transaction-");
    std::vector<Change> changes;
    std::set<std::wstring, OrdinalLess> conflicts;
    for (const auto& entry : entries) {
      const auto stem = std::to_wstring(changes.size());
      const auto payload = stage.path / (stem + L".new");
      const auto original = stage.path / (L"原文件-" + entry.name);
      const auto target = callbacks.user_data_dir / entry.name;
      CopyBytes(manifest.parent_path() / entry.name, payload);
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
      } else if (answer != IDYES) {
        throw Error(L"已取消恢复。");
      }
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
      throw Error(L"已取消恢复。");
    ApplyChanges(callbacks, stage, changes, preflight);
    if (status) {
      *status = L"已恢复并部署 " + std::to_wstring(changes.size()) +
                L" 个配置文件；备份与用户词库未修改。";
    }
    return true;
  });
}

bool ImportRecipesAtPath(const ManagementCenterCallbacks& callbacks,
                         const fs::path& source,
                         bool folder,
                         bool confirm,
                         std::wstring* status,
                         std::wstring* error) {
  return Guard(error, [&] {
    ImportRecipesAtPathImpl(callbacks, nullptr, source, folder, confirm, status);
    return true;
  });
}

bool ImportRecipes(const ManagementCenterCallbacks& callbacks,
                   HWND owner,
                   bool folder,
                   bool package,
                   std::wstring* status,
                   std::wstring* error) {
  return Guard(error, [&] {
    fs::path source;
    if (folder) {
      source = PickPath(owner, L"选择包含方案和配套词典的文件夹", true,
                        nullptr, L"", nullptr, false);
    } else if (package) {
      source = PickPath(owner, L"选择方案压缩包（.zip）", false, L"*.zip",
                        L"方案压缩包", nullptr, false);
    } else {
      source = PickPath(owner, L"选择一个 .schema.yaml 或 .dict.yaml 文件",
                        false, L"*.schema.yaml;*.dict.yaml",
                        L"方案和词典 YAML", nullptr, false);
    }
    if (source.empty()) {
      if (status)
        *status = L"已取消导入。";
      return true;
    }
    ImportRecipesAtPathImpl(callbacks, owner, source, folder, true, status);
    return true;
  });
}

namespace {

constexpr char kPageSizePatchKey[] = "menu/page_size";
constexpr char kPageSizeGenerator[] = "Weasel::EndfieldPageSize";

struct PageSizePatch {
  bool present = false;
  int value = weasel::kEndfieldPageSizeUnset;
};

PageSizePatch ReadPageSizePatch(const fs::path& file) {
  std::error_code probe;
  if (!fs::is_regular_file(file, probe) || probe)
    return {};
  // Rime's path syntax splits every '/', while the custom-settings writer
  // stores patch keys literally ("menu/page_size") to keep patch semantics.
  // config_get_int("patch/menu/page_size") therefore cannot address the key;
  // read the bounded flat form instead.
  const auto parsed =
      weasel::ReadEndfieldPageSizePatch(ReadBounded(file, kYamlLimit, false));
  return {parsed.present, parsed.value};
}

// The settings host normally creates default.custom.yaml at startup, but a
// maintenance-only host may not. An empty custom file loads cleanly and the
// levers writer adds the patch map; the appearance transaction snapshots the
// file and removes it again if the operation fails.
bool EnsureCustomSettings(const fs::path& file) {
  if (CheckFile(file))
    return true;
  Handle created(CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr,
                             CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (created.value != INVALID_HANDLE_VALUE)
    return true;
  return CheckFile(file);
}

// Writes the menu/page_size patch through the levers custom-settings writer so
// the user's other patch keys survive. Removal uses an empty RimeConfig: the
// levers writer stores a null item for that literal patch key, and its YAML
// emitter skips null map entries, so only our key disappears.
bool SavePageSizePlan(const fs::path& file, const EndfieldPageSizePlan& plan) {
  if (plan.action == EndfieldPageSizeAction::kNone)
    return true;
  auto* rime = rime_get_api();
  auto* module = rime ? rime->find_module("levers") : nullptr;
  auto* api =
      module ? reinterpret_cast<RimeLeversApi*>(module->get_api()) : nullptr;
  if (!api || !RIME_API_AVAILABLE(api, customize_item) ||
      !RIME_API_AVAILABLE(api, customize_int))
    return false;
  if (!EnsureCustomSettings(file))
    return false;
  RimeCustomSettings* settings =
      api->custom_settings_init("default", kPageSizeGenerator);
  if (!settings)
    return false;
  bool ok = api->load_settings(settings) != False;
  if (ok && plan.action == EndfieldPageSizeAction::kWrite)
    ok = api->customize_int(settings, kPageSizePatchKey, plan.value) != False;
  if (ok && plan.action == EndfieldPageSizeAction::kRemove) {
    RimeConfig empty{};
    if (rime->config_init(&empty)) {
      ok = api->customize_item(settings, kPageSizePatchKey, &empty) != False;
      rime->config_close(&empty);
    } else {
      ok = false;
    }
  }
  if (ok)
    ok = api->save_settings(settings) != False;
  api->custom_settings_destroy(settings);
  return ok;
}

}  // namespace

bool ApplyAppearance(const ManagementCenterCallbacks& callbacks,
                     const EndfieldAppearance& appearance,
                     const std::string& light_scheme,
                     const std::string& dark_scheme,
                     std::wstring* error) {
  if (!callbacks.run_maintenance)
    return SetError(error, L"此入口没有部署和维护功能。");
  return Guard(error, [&] {
    FileSnapshot appearance_file, settings_file, page_size_file;
    appearance_file.Capture(callbacks.user_data_dir / kAppearanceFile);
    settings_file.Capture(callbacks.user_data_dir / L"weasel.custom.yaml");
    page_size_file.Capture(callbacks.user_data_dir / L"default.custom.yaml");
    const auto operation = [&]() -> int {
      try {
        UIStyleSettings settings;
        auto* api = reinterpret_cast<RimeLeversApi*>(
            rime_get_api()->find_module("levers")->get_api());
        if (!api || !api->load_settings(settings.settings()))
          return 1;
        const auto original_scheme = settings.GetActiveColorScheme();
        const bool light_changed = !light_scheme.empty() && light_scheme != original_scheme;
        const bool dark_changed = !dark_scheme.empty() && dark_scheme != settings.GetDarkColorScheme();
        if (light_changed)
          settings.SelectColorScheme(light_scheme);
        if (dark_changed &&
            !api->customize_string(settings.settings(), "style/color_scheme_dark",
                                   dark_scheme.c_str()))
          return 1;
        if (!settings.ApplyColorPatches({}, original_scheme))
          return 1;
        if ((light_changed || dark_changed) && !api->save_settings(settings.settings()))
          return 1;
        // Page size ownership lives in the appearance file, not in the draft:
        // the settings window may reset its draft struct at any time, and a
        // reset must still be able to restore an independently authored patch.
        weasel::EndfieldAppearance saved = appearance;
        const weasel::EndfieldAppearance persisted =
            weasel::LoadEndfieldAppearance();
        saved.page_size_owned = persisted.page_size_owned;
        saved.page_size_previous = persisted.page_size_previous;
        saved.page_size_applied = persisted.page_size_applied;
        const bool page_size_needed =
            weasel::ValidEndfieldPageSize(saved.candidate_count) ||
            saved.page_size_owned != 0;
        if (page_size_needed) {
          const PageSizePatch patch = ReadPageSizePatch(
              callbacks.user_data_dir / L"default.custom.yaml");
          weasel::EndfieldPageSizeState state;
          state.owned = saved.page_size_owned != 0;
          state.previous = saved.page_size_previous;
          state.applied = saved.page_size_applied;
          const weasel::EndfieldPageSizePlan plan =
              weasel::PlanEndfieldPageSize(state, saved.candidate_count,
                                           patch.present, patch.value);
          if (!SavePageSizePlan(callbacks.user_data_dir / L"default.custom.yaml",
                                plan))
            return 1;
          saved.page_size_owned = plan.state.owned ? 1 : 0;
          saved.page_size_previous = plan.state.previous;
          saved.page_size_applied = plan.state.applied;
        }
        if (!weasel::SaveEndfieldAppearance(saved))
          return 1;
        return 0;
      } catch (...) {
        return 1;
      }
    };
    const auto rollback = [&]() {
      const bool appearance_restored = appearance_file.Restore();
      const bool settings_restored = settings_file.Restore();
      const bool page_size_restored = page_size_file.Restore();
      if (!appearance_restored || !settings_restored || !page_size_restored)
        throw std::runtime_error("could not restore appearance files");
    };
    if (callbacks.run_maintenance(operation, rollback) != 0)
      throw Error(L"外观未能保存，已尝试恢复原配置。");
    return true;
  });
}

std::filesystem::path PickFolder(HWND owner,
                                 const wchar_t* title,
                                 std::wstring* error) {
  try {
    return PickPath(owner, title, true, nullptr, nullptr, nullptr, false);
  } catch (const Error& failure) {
    if (error)
      *error = failure.what();
    return {};
  }
}

std::filesystem::path PickOpenFile(HWND owner,
                                   const wchar_t* title,
                                   const wchar_t* pattern,
                                   const wchar_t* label,
                                   std::wstring* error) {
  try {
    return PickPath(owner, title, false, pattern, label, nullptr, false);
  } catch (const Error& failure) {
    if (error)
      *error = failure.what();
    return {};
  }
}

std::filesystem::path PickSaveFile(HWND owner,
                                   const wchar_t* title,
                                   const wchar_t* pattern,
                                   const wchar_t* label,
                                   const wchar_t* default_name,
                                   std::wstring* error) {
  try {
    return PickPath(owner, title, false, pattern, label, default_name, true);
  } catch (const Error& failure) {
    if (error)
      *error = failure.what();
    return {};
  }
}

const wchar_t* SairaLicenseText() {
  static std::wstring text;
  if (text.empty()) {
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_SAIRA_LICENSE),
                                   RT_RCDATA);
    if (resource) {
      HGLOBAL loaded = LoadResource(nullptr, resource);
      const DWORD size = SizeofResource(nullptr, resource);
      const char* data = loaded ? static_cast<const char*>(LockResource(loaded))
                                : nullptr;
      if (data && size) {
        const int wide_size = MultiByteToWideChar(CP_UTF8, 0, data, size, nullptr, 0);
        if (wide_size > 0) {
          text.resize(wide_size);
          MultiByteToWideChar(CP_UTF8, 0, data, size, text.data(), wide_size);
        }
      }
    }
    if (text.empty())
      text = L"Saira\nCopyright 2020 The Saira Project Authors\n"
             L"SIL Open Font License 1.1\nhttps://scripts.sil.org/OFL";
  }
  return text.c_str();
}

}  // namespace weasel::deployer
