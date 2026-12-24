#pragma once

#include "ManagementCenter.h"

#include <EndfieldAppearance.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace weasel::deployer {

struct SchemaItem {
  std::string id;
  std::wstring name;
  std::wstring author;
  std::wstring description;
  std::wstring path;
  bool selected = false;
};

struct DictionaryItem {
  std::wstring name;
};

struct BackupFileItem {
  std::wstring name;
  std::uintmax_t size = 0;
  std::string checksum;
};

using BackupManifestItem = BackupFileItem;

// Coarse, real stages of a deployment transaction. A windowed host installs a
// DeployStageScope on the thread that runs the transaction; the same thread
// reports stages here, so the synchronous transaction and its rollback stay
// untouched and no cross-thread Rime calls are introduced.
enum class DeployStage {
  Preparing = 0,
  ApplyingSelection,
  Deploying,
  Resuming,
};

using DeployStageReporter = std::function<void(DeployStage)>;

// No-ops when the calling thread has no scope installed; a reporter that throws
// never breaks the deployment.
void ReportDeployStage(DeployStage stage);

// Installs |reporter| for the current thread while alive. Nested scopes restore
// the reporter they replaced.
class DeployStageScope {
 public:
  explicit DeployStageScope(DeployStageReporter reporter);
  ~DeployStageScope();
  DeployStageScope(const DeployStageScope&) = delete;
  DeployStageScope& operator=(const DeployStageScope&) = delete;

 private:
  std::shared_ptr<DeployStageReporter> reporter_;
};

// All functions are synchronous and report failure through |error|. They never
// throw. Owners that need maintenance take the host callbacks so the deployer
// keeps its single security and sequencing model.
bool LoadSchemas(std::vector<SchemaItem>* result, std::wstring* error);
bool ApplySchemas(const ManagementCenterCallbacks& callbacks,
                  const std::vector<std::string>& selected,
                  std::wstring* error);

// Brings the user's saved schema selection back in line with the schemas that
// this release actually ships. Selections that still resolve (including
// user-installed schemes) are preserved, stale ids are dropped, and when
// nothing survives the bundled default list takes over. The file is only
// rewritten when a migration is needed. |applied| reports whether the
// selection was rewritten and deployed.
bool ReconcileSchemaSelection(const ManagementCenterCallbacks& callbacks,
                              bool* applied,
                              std::wstring* status,
                              std::wstring* error);

// When nothing in |schemas| is selected (for example after an upgrade retired
// every previously selected scheme), preselects the bundled default list so the
// install picker starts from a valid set. Never throws.
void PreselectDefaultSchemas(std::vector<SchemaItem>* schemas);

bool LoadDictionaries(std::vector<DictionaryItem>* result,
                      std::wstring* snapshot_dir,
                      std::wstring* error);
bool BackupDictionary(const ManagementCenterCallbacks& callbacks,
                      const std::wstring& name,
                      std::wstring* snapshot_path,
                      std::wstring* error);
bool RestoreDictionary(const ManagementCenterCallbacks& callbacks,
                       const std::wstring& snapshot_path,
                       std::wstring* error);
bool ExportDictionary(const ManagementCenterCallbacks& callbacks,
                      const std::wstring& name,
                      const std::filesystem::path& text_file,
                      int* count,
                      std::wstring* error);
bool ImportDictionary(const ManagementCenterCallbacks& callbacks,
                      const std::wstring& name,
                      const std::filesystem::path& text_file,
                      int* count,
                      std::wstring* error);

bool ListBackupFiles(const ManagementCenterCallbacks& callbacks,
                     std::vector<BackupFileItem>* result,
                     std::wstring* error);
bool CreateBackup(const ManagementCenterCallbacks& callbacks,
                  const std::vector<std::wstring>& names,
                  const std::filesystem::path& parent,
                  std::filesystem::path* created,
                  std::wstring* error);
bool ReadBackupManifest(const std::filesystem::path& manifest,
                        std::vector<BackupManifestItem>* result,
                        std::wstring* error);
bool RestoreBackup(const ManagementCenterCallbacks& callbacks,
                   HWND owner,
                   const std::filesystem::path& manifest,
                   const std::vector<std::wstring>& names,
                   std::wstring* status,
                   std::wstring* error);

// Import keeps the legacy safe flow: the file set and user-data conflicts are
// checked before confirmation, and files already owned by the user are never
// overwritten. Shared-only files with the same relative path may be shadowed
// by the imported package in the user data directory.
// |package| opens the picker for a .zip scheme package instead of a single
// YAML file; the archive is unpacked into a staging directory and then goes
// through exactly the same transaction.
bool ImportRecipes(const ManagementCenterCallbacks& callbacks,
                   HWND owner,
                   bool folder,
                   bool package,
                   std::wstring* status,
                   std::wstring* error);

// Same import transaction as ImportRecipes, but with an explicit source path.
// A |source| ending in .zip is unpacked first, so |folder| stays false for
// packages. Used by the native verification host; the UI entry keeps using
// the picker.
bool ImportRecipesAtPath(const ManagementCenterCallbacks& callbacks,
                         const std::filesystem::path& source,
                         bool folder,
                         bool confirm,
                         std::wstring* status,
                         std::wstring* error);

bool ApplyAppearance(const ManagementCenterCallbacks& callbacks,
                     const EndfieldAppearance& appearance,
                     const std::string& light_scheme,
                     const std::string& dark_scheme,
                     std::wstring* error);

std::filesystem::path PickFolder(HWND owner,
                                 const wchar_t* title,
                                 std::wstring* error);
std::filesystem::path PickOpenFile(HWND owner,
                                   const wchar_t* title,
                                   const wchar_t* pattern,
                                   const wchar_t* label,
                                   std::wstring* error);
std::filesystem::path PickSaveFile(HWND owner,
                                   const wchar_t* title,
                                   const wchar_t* pattern,
                                   const wchar_t* label,
                                   const wchar_t* default_name,
                                   std::wstring* error);

const wchar_t* SairaLicenseText();

}  // namespace weasel::deployer
