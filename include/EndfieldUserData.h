#pragma once

// Reusable, registry-free helpers for choosing and relocating the EndfieldIME
// Rime user data directory. Both WeaselSetup and WeaselDeployer include this
// header. The helpers only touch the filesystem and known folders; callers own
// registry access, service maintenance and Rime sequencing. That split keeps the
// helper safe to exercise from standalone tests without mutating HKCU.

#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace weasel::userdata {

namespace fs = std::filesystem;

inline bool SameOrdinal(const std::wstring& left, const std::wstring& right) {
  if (left.empty() || right.empty())
    return left.empty() && right.empty();
  const int left_size = static_cast<int>(left.size());
  const int right_size = static_cast<int>(right.size());
  return CompareStringOrdinal(left.data(), left_size, right.data(), right_size,
                              TRUE) == CSTR_EQUAL;
}

inline std::wstring TrimPathForCompare(std::wstring value) {
  while (value.size() > 3 &&
         (value.back() == L'\\' || value.back() == L'/'))
    value.pop_back();
  return value;
}

inline std::wstring NormalizedPathText(const fs::path& path) {
  return TrimPathForCompare(path.lexically_normal().native());
}

inline bool SamePath(const fs::path& left, const fs::path& right) {
  return SameOrdinal(NormalizedPathText(left), NormalizedPathText(right));
}

// True when |child| equals |parent| or lives below it. Both paths must be
// absolute and are compared case-insensitively without resolving links.
inline bool PathContains(const fs::path& parent, const fs::path& child) {
  std::wstring parent_text = NormalizedPathText(parent);
  std::wstring child_text = NormalizedPathText(child);
  if (parent_text.empty() || child_text.empty())
    return false;
  if (!parent_text.empty() && parent_text.back() != L'\\')
    parent_text.push_back(L'\\');
  if (child_text.size() < parent_text.size())
    return false;
  return CompareStringOrdinal(child_text.data(),
                              static_cast<int>(parent_text.size()),
                              parent_text.data(),
                              static_cast<int>(parent_text.size()), TRUE) ==
         CSTR_EQUAL;
}

inline bool IsLocalAbsolutePath(const fs::path& path) {
  if (!path.is_absolute())
    return false;
  const std::wstring root = path.root_name().native();
  if (root.size() != 2 || root[1] != L':')
    return false;
  const wchar_t drive = root[0];
  return (drive >= L'A' && drive <= L'Z') || (drive >= L'a' && drive <= L'z');
}

inline std::wstring FormatWin32Error(DWORD code) {
  wchar_t* buffer = nullptr;
  const DWORD length = FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
          FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, code, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
  std::wstring message;
  if (length && buffer) {
    message.assign(buffer, length);
    while (!message.empty() &&
           (message.back() == L'\r' || message.back() == L'\n' ||
            message.back() == L' '))
      message.pop_back();
  }
  if (buffer)
    LocalFree(buffer);
  return message;
}

inline DWORD FileAttributes(const fs::path& path) {
  return GetFileAttributesW(path.c_str());
}

inline bool IsReparsePoint(DWORD attributes) {
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

inline std::filesystem::path KnownFolderPath(REFKNOWNFOLDERID folder,
                                             std::wstring* error) {
  PWSTR raw = nullptr;
  const HRESULT hr = SHGetKnownFolderPath(folder, KF_FLAG_DEFAULT, nullptr, &raw);
  if (FAILED(hr) || !raw) {
    if (error)
      *error = L"无法解析 Windows 已知文件夹路径（错误 " +
               std::to_wstring(static_cast<unsigned long>(hr)) + L"）。";
    if (raw)
      CoTaskMemFree(raw);
    return {};
  }
  std::filesystem::path result(raw);
  CoTaskMemFree(raw);
  if (result.empty() && error)
    *error = L"Windows 已知文件夹路径为空。";
  return result;
}

inline std::filesystem::path DefaultDocumentsUserDirectory(
    std::wstring* error) {
  const auto documents = KnownFolderPath(FOLDERID_Documents, error);
  if (documents.empty())
    return {};
  return documents / L"EndfieldIME";
}

inline std::filesystem::path DefaultAppDataUserDirectory(std::wstring* error) {
  const auto appdata = KnownFolderPath(FOLDERID_RoamingAppData, error);
  if (!appdata.empty())
    return appdata / L"EndfieldIME";

  wchar_t expanded[MAX_PATH] = {0};
  const DWORD length =
      ExpandEnvironmentStringsW(L"%APPDATA%\\EndfieldIME", expanded,
                                _countof(expanded));
  if (length > 1 && length <= _countof(expanded))
    return std::filesystem::path(expanded);
  if (error && error->empty())
    *error = L"无法解析 AppData 用户目录。";
  return {};
}

inline bool DirectoryIsEmpty(const fs::path& path, std::wstring* error) {
  std::error_code ec;
  const bool empty = fs::is_empty(path, ec);
  if (ec) {
    if (error)
      *error = L"无法检查目标目录是否为空：\n" + path.wstring() + L"\n" +
               FormatWin32Error(static_cast<DWORD>(ec.value()));
    return false;
  }
  return empty;
}

// Validates every existing component without following reparse points. Missing
// trailing components are allowed because the caller will create them.
inline bool ValidateDirectoryChain(const fs::path& path,
                                    bool allow_reparse,
                                    std::wstring* error) {
  if (!IsLocalAbsolutePath(path)) {
    if (error)
      *error = L"请选择本地磁盘上的绝对目录：\n" + path.wstring();
    return false;
  }
  const fs::path normalized = path.lexically_normal();
  fs::path current = normalized.root_path();
  for (const auto& component : normalized.relative_path()) {
    if (component.empty() || component == L".")
      continue;
    if (component == L"..") {
      if (error)
        *error = L"目录不能包含上级跳转：\n" + path.wstring();
      return false;
    }
    current /= component;
    const DWORD attributes = FileAttributes(current);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
      const DWORD code = GetLastError();
      if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
        break;
      if (error)
        *error = L"无法检查目录：\n" + current.wstring() + L"\n" +
                 FormatWin32Error(code);
      return false;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
      if (error)
        *error = L"路径中存在同名文件而不是目录：\n" + current.wstring();
      return false;
    }
    if (!allow_reparse && IsReparsePoint(attributes)) {
      if (error)
        *error = L"目录路径包含链接或重解析点，未继续：\n" + current.wstring();
      return false;
    }
  }
  return true;
}

inline bool ProbeDirectoryWritable(const fs::path& directory,
                                    std::wstring* error) {
  SYSTEMTIME now{};
  GetSystemTime(&now);
  const std::wstring name =
      L".endfield-write-probe-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
      std::to_wstring(GetTickCount64()) + L"-" +
      std::to_wstring(static_cast<unsigned>(now.wMilliseconds)) + L".tmp";
  const fs::path probe = directory / name;

  HANDLE file = CreateFileW(probe.c_str(), GENERIC_WRITE | DELETE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY |
                                            FILE_FLAG_DELETE_ON_CLOSE,
                            nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    const DWORD code = GetLastError();
    if (error)
      *error = L"目录不可写：\n" + directory.wstring() + L"\n" +
               FormatWin32Error(code);
    return false;
  }
  constexpr char payload[] = "probe";
  DWORD written = 0;
  const BOOL wrote = WriteFile(file, payload,
                               static_cast<DWORD>(sizeof(payload) - 1),
                               &written, nullptr);
  const BOOL flushed = wrote ? FlushFileBuffers(file) : FALSE;
  CloseHandle(file);
  if (!wrote || !flushed) {
    DeleteFileW(probe.c_str());
    const DWORD code = GetLastError();
    if (error)
      *error = L"目录写入验证失败：\n" + directory.wstring() + L"\n" +
               FormatWin32Error(code);
    return false;
  }
  // FILE_FLAG_DELETE_ON_CLOSE removes the probe when the handle closes. Keep a
  // best-effort cleanup for filters that keep the handle alive briefly.
  DeleteFileW(probe.c_str());
  return true;
}

struct EnsureDirectoryOptions {
  // Existing directories are accepted only when this is true.
  bool allow_existing = true;
  // Existing content is accepted only when this is true. Destination folders
  // for a move must be empty; the default/registered setup folder must not be.
  bool allow_non_empty = true;
  // Known-folder roots (for example a redirected Documents) may legitimately
  // be junctions. Custom destinations pass false.
  bool allow_reparse = true;
};

struct EnsureDirectoryResult {
  bool ok = false;
  bool created = false;
  std::wstring error;
  std::filesystem::path path;
};

inline EnsureDirectoryResult EnsureWritableDirectory(
    const fs::path& directory,
    const EnsureDirectoryOptions& options = {}) {
  EnsureDirectoryResult result;
  result.path = directory;
  if (directory.empty()) {
    result.error = L"用户目录路径为空。";
    return result;
  }
  const fs::path normalized = directory.lexically_normal();
  result.path = normalized;
  if (!ValidateDirectoryChain(normalized, options.allow_reparse,
                              &result.error))
    return result;

  const DWORD attributes = FileAttributes(normalized);
  const bool exists = attributes != INVALID_FILE_ATTRIBUTES;
  if (exists) {
    if (!options.allow_existing) {
      result.error = L"目标目录已存在：\n" + normalized.wstring();
      return result;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
      result.error = L"目标路径不是目录：\n" + normalized.wstring();
      return result;
    }
    if (!options.allow_reparse && IsReparsePoint(attributes)) {
      result.error = L"目标目录是链接或重解析点：\n" + normalized.wstring();
      return result;
    }
    if (!options.allow_non_empty &&
        !DirectoryIsEmpty(normalized, &result.error))
      return result;
  } else {
    const DWORD code = GetLastError();
    if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
      result.error = L"无法检查目标目录：\n" + normalized.wstring() + L"\n" +
                     FormatWin32Error(code);
      return result;
    }
    std::error_code ec;
    fs::create_directories(normalized, ec);
    if (ec) {
      result.error = L"无法创建用户目录：\n" + normalized.wstring() + L"\n" +
                     FormatWin32Error(static_cast<DWORD>(ec.value()));
      return result;
    }
    result.created = true;
  }

  if (!ProbeDirectoryWritable(normalized, &result.error))
    return result;
  result.ok = true;
  return result;
}

enum class ProfileEntryKind {
  Configuration,
  UserDictionary,
  Font,
  Other,
  GeneratedCache,
};

inline bool EndsWithNoCase(const std::wstring& text,
                           const wchar_t* suffix) {
  const size_t length = wcslen(suffix);
  if (text.size() < length)
    return false;
  return SameOrdinal(text.substr(text.size() - length), suffix);
}

inline bool IsGeneratedFileName(const std::wstring& name) {
  return EndsWithNoCase(name, L".log") || EndsWithNoCase(name, L".tmp") ||
         EndsWithNoCase(name, L".lock") || EndsWithNoCase(name, L".swp") ||
         SameOrdinal(name, L"rime.log");
}

inline bool IsFontFileName(const std::wstring& name) {
  return EndsWithNoCase(name, L".ttf") || EndsWithNoCase(name, L".otf") ||
         EndsWithNoCase(name, L".ttc") || EndsWithNoCase(name, L".otc") ||
         EndsWithNoCase(name, L".woff") || EndsWithNoCase(name, L".woff2");
}

inline bool IsGeneratedTopLevelDirectory(const std::wstring& name) {
  // build/ and logs/ are compiled output; sync/ is a derived snapshot store.
  // None of them is needed to preserve the profile, and copying a stale build
  // tree would mask deployment problems in the new location.
  return SameOrdinal(name, L"build") || SameOrdinal(name, L"logs") ||
         SameOrdinal(name, L"sync");
}

inline ProfileEntryKind ClassifyProfileEntry(const fs::path& relative,
                                             bool directory) {
  const std::wstring name = relative.filename().native();
  if (directory) {
    if (relative.parent_path().empty() && IsGeneratedTopLevelDirectory(name))
      return ProfileEntryKind::GeneratedCache;
    if (EndsWithNoCase(name, L".userdb"))
      return ProfileEntryKind::UserDictionary;
    if (SameOrdinal(name, L"fonts"))
      return ProfileEntryKind::Font;
    return ProfileEntryKind::Other;
  }
  if (IsGeneratedFileName(name))
    return ProfileEntryKind::GeneratedCache;
  if (EndsWithNoCase(name, L".yaml") || EndsWithNoCase(name, L".yml") ||
      EndsWithNoCase(name, L".json") || EndsWithNoCase(name, L".txt") ||
      EndsWithNoCase(name, L".tpl") || EndsWithNoCase(name, L".lua"))
    return ProfileEntryKind::Configuration;
  if (EndsWithNoCase(name, L".userdb") ||
      EndsWithNoCase(name, L".userdb.txt"))
    return ProfileEntryKind::UserDictionary;
  if (IsFontFileName(name))
    return ProfileEntryKind::Font;
  return ProfileEntryKind::Other;
}

struct MovePlan {
  std::filesystem::path source;
  std::filesystem::path destination;
  std::vector<std::filesystem::path> directories;
  std::vector<std::filesystem::path> files;
  std::vector<std::filesystem::path> skipped;
  std::size_t file_count = 0;
  std::size_t configuration_count = 0;
  std::size_t user_dictionary_count = 0;
  std::size_t font_count = 0;
  std::size_t skipped_count = 0;
  std::uintmax_t total_bytes = 0;
  bool destination_existed = false;
};

inline bool SameOrNestedPath(const fs::path& left, const fs::path& right) {
  std::error_code left_error;
  std::error_code right_error;
  const fs::path canonical_left = fs::weakly_canonical(left, left_error);
  const fs::path canonical_right = fs::weakly_canonical(right, right_error);
  const fs::path& a = left_error ? left : canonical_left;
  const fs::path& b = right_error ? right : canonical_right;
  return PathContains(a, b) || PathContains(b, a);
}

inline bool CheckFreeSpace(const fs::path& destination,
                           std::uintmax_t required,
                           std::wstring* error) {
  ULARGE_INTEGER free_bytes{};
  const std::wstring root = destination.root_path().native();
  if (!GetDiskFreeSpaceExW(root.c_str(), nullptr, nullptr, &free_bytes))
    return true;  // The copy itself will report a useful error.
  constexpr std::uintmax_t reserve = 16ull * 1024 * 1024;
  if (free_bytes.QuadPart < required ||
      free_bytes.QuadPart - required < reserve) {
    if (error)
      *error = L"目标磁盘可用空间不足：\n" + destination.root_path().wstring();
    return false;
  }
  return true;
}

// Enumerates the profile to copy. Generated caches are recorded in
// plan.skipped and never read. Any link/reparse point below the source root is
// rejected instead of followed, so the copy cannot escape the profile.
inline bool BuildMovePlan(const std::filesystem::path& source,
                          const std::filesystem::path& destination,
                          MovePlan* plan,
                          std::wstring* error) {
  if (!plan) {
    if (error)
      *error = L"内部错误：没有迁移计划缓冲区。";
    return false;
  }
  if (error)
    error->clear();
  *plan = MovePlan{};
  plan->source = source.lexically_normal();
  plan->destination = destination.lexically_normal();

  if (plan->source.empty() || plan->destination.empty())
    return false;
  if (!IsLocalAbsolutePath(plan->source) ||
      !IsLocalAbsolutePath(plan->destination)) {
    if (error)
      *error = L"源目录和目标目录都必须是本地绝对路径。";
    return false;
  }
  if (SamePath(plan->source, plan->destination)) {
    if (error)
      *error = L"新目录不能与当前用户目录相同。";
    return false;
  }
  if (SameOrNestedPath(plan->source, plan->destination)) {
    if (error)
      *error = L"新目录不能位于当前用户目录内，也不能包含当前用户目录。";
    return false;
  }

  const DWORD source_attributes = FileAttributes(plan->source);
  if (source_attributes == INVALID_FILE_ATTRIBUTES ||
      (source_attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    if (error)
      *error = L"当前用户目录不存在或不是目录：\n" + plan->source.wstring();
    return false;
  }
  // The user selected this location through the system folder picker; allow a
  // redirected parent (Documents may be a junction) but still reject a
  // destination that is itself a link.
  if (!ValidateDirectoryChain(plan->destination, true, error))
    return false;

  const DWORD destination_attributes = FileAttributes(plan->destination);
  if (destination_attributes != INVALID_FILE_ATTRIBUTES) {
    if ((destination_attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        IsReparsePoint(destination_attributes)) {
      if (error)
        *error = L"目标不是可用的普通目录：\n" + plan->destination.wstring();
      return false;
    }
    plan->destination_existed = true;
    if (!DirectoryIsEmpty(plan->destination, error))
      return false;
  } else {
    const DWORD code = GetLastError();
    if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
      if (error)
        *error = L"无法检查目标目录：\n" + plan->destination.wstring() + L"\n" +
                 FormatWin32Error(code);
      return false;
    }
  }

  const auto fail = [&](const fs::path& path, const std::wstring& why) {
    if (error)
      *error = why + L"\n" + path.wstring();
    return false;
  };

  std::vector<fs::path> pending;
  std::error_code ec;
  for (fs::directory_iterator it(plan->source, ec), end; it != end; it.increment(ec)) {
    if (ec)
      return fail(plan->source, L"无法读取当前用户目录：" +
                                    FormatWin32Error(static_cast<DWORD>(ec.value())));
    pending.push_back(it->path());
  }
  if (ec)
    return fail(plan->source, L"无法读取当前用户目录：" +
                                  FormatWin32Error(static_cast<DWORD>(ec.value())));

  // A stable order keeps status messages and rollback deterministic.
  std::sort(pending.begin(), pending.end(),
            [](const fs::path& left, const fs::path& right) {
              return SameOrdinal(left.native(), right.native())
                         ? false
                         : CompareStringOrdinal(left.native().c_str(), -1,
                                                right.native().c_str(), -1,
                                                TRUE) == CSTR_LESS_THAN;
            });

  struct PendingEntry {
    fs::path path;
    ProfileEntryKind top_kind = ProfileEntryKind::Other;
  };
  std::vector<PendingEntry> stack;
  stack.reserve(pending.size());
  for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
    const DWORD attributes = FileAttributes(*it);
    if (attributes == INVALID_FILE_ATTRIBUTES)
      return fail(*it, L"无法读取文件属性：");
    if (IsReparsePoint(attributes))
      return fail(*it, L"用户目录中存在链接或重解析点，未继续：");
    const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const fs::path relative = it->lexically_relative(plan->source);
    const ProfileEntryKind kind = ClassifyProfileEntry(relative, directory);
    if (kind == ProfileEntryKind::GeneratedCache) {
      plan->skipped.push_back(relative);
      ++plan->skipped_count;
      continue;
    }
    stack.push_back({*it, kind});
  }

  while (!stack.empty()) {
    const PendingEntry entry = stack.back();
    stack.pop_back();
    const fs::path absolute = entry.path;
    const fs::path relative = absolute.lexically_relative(plan->source);
    const DWORD attributes = FileAttributes(absolute);
    if (attributes == INVALID_FILE_ATTRIBUTES)
      return fail(absolute, L"无法读取文件属性：");
    if (IsReparsePoint(attributes))
      return fail(absolute, L"用户目录中存在链接或重解析点，未继续：");

    const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (!directory) {
      std::error_code size_error;
      const std::uintmax_t size = fs::file_size(absolute, size_error);
      if (size_error)
        return fail(absolute, L"无法读取文件大小：" +
                                  FormatWin32Error(static_cast<DWORD>(size_error.value())));
      plan->files.push_back(relative);
      plan->total_bytes += size;
      ++plan->file_count;
      if (entry.top_kind == ProfileEntryKind::Configuration)
        ++plan->configuration_count;
      else if (entry.top_kind == ProfileEntryKind::UserDictionary)
        ++plan->user_dictionary_count;
      else if (entry.top_kind == ProfileEntryKind::Font)
        ++plan->font_count;
      continue;
    }

    plan->directories.push_back(relative);

    std::error_code iter_error;
    std::vector<fs::path> children;
    for (fs::directory_iterator child(absolute, iter_error), end;
         child != end; child.increment(iter_error)) {
      if (iter_error)
        return fail(absolute, L"无法读取目录：" +
                                  FormatWin32Error(static_cast<DWORD>(iter_error.value())));
      children.push_back(child->path());
    }
    if (iter_error)
      return fail(absolute, L"无法读取目录：" +
                                FormatWin32Error(static_cast<DWORD>(iter_error.value())));
    std::sort(children.begin(), children.end(),
              [](const fs::path& left, const fs::path& right) {
                return CompareStringOrdinal(left.native().c_str(), -1,
                                            right.native().c_str(), -1,
                                            TRUE) == CSTR_LESS_THAN;
              });
    for (auto child = children.rbegin(); child != children.rend(); ++child) {
      const std::wstring name = child->filename().native();
      const DWORD child_attributes = FileAttributes(*child);
      if (child_attributes == INVALID_FILE_ATTRIBUTES)
        return fail(*child, L"无法读取文件属性：");
      if ((child_attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
          IsGeneratedFileName(name)) {
        plan->skipped.push_back(child->lexically_relative(plan->source));
        ++plan->skipped_count;
        continue;
      }
      stack.push_back({*child, entry.top_kind});
    }
  }

  if (!CheckFreeSpace(plan->destination, plan->total_bytes, error))
    return false;
  return true;
}

inline std::wstring MovePlanSummary(const MovePlan& plan) {
  std::wstring text =
      L"将复制 " + std::to_wstring(plan.file_count) + L" 个文件（" +
      std::to_wstring(plan.total_bytes) + L" 字节）：配置 " +
      std::to_wstring(plan.configuration_count) + L"、用户词库 " +
      std::to_wstring(plan.user_dictionary_count) + L"、字体 " +
      std::to_wstring(plan.font_count);
  if (plan.skipped_count)
    text += L"；跳过 " + std::to_wstring(plan.skipped_count) +
            L" 个可重建缓存";
  return text;
}

// Deletes only files and directories recorded in the plan. The destination is
// removed only when this transaction created it; a pre-existing empty folder is
// left in place. Best-effort: returns an error when something remains.
inline bool RemoveMovePlanCopies(const MovePlan& plan, std::wstring* error) {
  std::wstring first_error;
  for (auto it = plan.files.rbegin(); it != plan.files.rend(); ++it) {
    const fs::path target = plan.destination / *it;
    // CopyFile preserves the read-only attribute; a rollback must still be able
    // to remove the copy.
    SetFileAttributesW(target.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (!DeleteFileW(target.c_str())) {
      const DWORD code = GetLastError();
      if (code != ERROR_FILE_NOT_FOUND && first_error.empty())
        first_error = L"无法删除复制文件：\n" + target.wstring() + L"\n" +
                      FormatWin32Error(code);
    }
  }
  for (auto it = plan.directories.rbegin(); it != plan.directories.rend(); ++it) {
    const fs::path target = plan.destination / *it;
    if (!RemoveDirectoryW(target.c_str())) {
      const DWORD code = GetLastError();
      if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND &&
          first_error.empty())
        first_error = L"无法删除复制目录：\n" + target.wstring() + L"\n" +
                      FormatWin32Error(code);
    }
  }
  if (!plan.destination_existed && !RemoveDirectoryW(plan.destination.c_str())) {
    const DWORD code = GetLastError();
    if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND &&
        first_error.empty())
      first_error = L"无法删除新建的目标目录：\n" + plan.destination.wstring() +
                    L"\n" + FormatWin32Error(code);
  }
  if (error)
    *error = first_error;
  return first_error.empty();
}

// Copies the plan without overwriting. On failure every file this call created
// is removed again and the destination is restored to the state BuildMovePlan
// observed.
inline std::wstring CleanupPartialCopy(const MovePlan& plan,
                                             const std::vector<fs::path>& copied) {
  std::wstring first_error;
  for (auto it = copied.rbegin(); it != copied.rend(); ++it) {
    const fs::path target = plan.destination / *it;
    SetFileAttributesW(target.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (!DeleteFileW(target.c_str())) {
      const DWORD code = GetLastError();
      if (code != ERROR_FILE_NOT_FOUND && first_error.empty())
        first_error = L"无法删除本次复制的文件：\n" + target.wstring() + L"\n" +
                      FormatWin32Error(code);
    }
  }
  // RemoveDirectory only succeeds when the directory is empty, so a foreign
  // file that appeared after planning is never deleted.
  for (auto it = plan.directories.rbegin(); it != plan.directories.rend(); ++it) {
    const fs::path target = plan.destination / *it;
    if (!RemoveDirectoryW(target.c_str())) {
      const DWORD code = GetLastError();
      if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND &&
          code != ERROR_DIR_NOT_EMPTY && first_error.empty())
        first_error = L"无法删除本次创建的目录：\n" + target.wstring() + L"\n" +
                      FormatWin32Error(code);
    }
  }
  if (!plan.destination_existed && !RemoveDirectoryW(plan.destination.c_str())) {
    const DWORD code = GetLastError();
    if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND &&
        code != ERROR_DIR_NOT_EMPTY && first_error.empty())
      first_error = L"无法删除本次创建的目标目录：\n" +
                    plan.destination.wstring() + L"\n" + FormatWin32Error(code);
  }
  return first_error;
}

// Copies the plan without overwriting. On failure every file this call created
// is removed again; files that appeared concurrently are left untouched.
inline bool ExecuteMovePlan(const MovePlan& plan, std::wstring* error) {
  if (!plan.destination_existed) {
    if (!CreateDirectoryW(plan.destination.c_str(), nullptr)) {
      const DWORD code = GetLastError();
      if (code != ERROR_ALREADY_EXISTS) {
        if (error)
          *error = L"无法创建目标目录：\n" + plan.destination.wstring() + L"\n" +
                   FormatWin32Error(code);
        return false;
      }
    }
  }

  for (const auto& relative : plan.directories) {
    const fs::path target = plan.destination / relative;
    if (!CreateDirectoryW(target.c_str(), nullptr)) {
      const DWORD code = GetLastError();
      if (code != ERROR_ALREADY_EXISTS) {
        const std::wstring cleanup = CleanupPartialCopy(plan, {});
        if (error) {
          *error = L"无法创建目录：\n" + target.wstring() + L"\n" +
                   FormatWin32Error(code);
          if (!cleanup.empty())
            *error += L"\n" + cleanup;
        }
        return false;
      }
    }
  }

  std::vector<fs::path> copied;
  copied.reserve(plan.files.size());
  for (const auto& relative : plan.files) {
    const fs::path source = plan.source / relative;
    const fs::path target = plan.destination / relative;
    if (!CopyFileW(source.c_str(), target.c_str(), TRUE)) {
      const DWORD code = GetLastError();
      const std::wstring cleanup = CleanupPartialCopy(plan, copied);
      if (error) {
        *error = L"复制失败，目标目录未覆盖任何文件：\n" + source.wstring() +
                 L"\n" + FormatWin32Error(code);
        if (!cleanup.empty())
          *error += L"\n" + cleanup;
      }
      return false;
    }
    copied.push_back(relative);
  }
  return true;
}

}  // namespace weasel::userdata
