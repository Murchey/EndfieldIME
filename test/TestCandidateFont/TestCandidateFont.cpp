// TestCandidateFont.cpp : isolated checks for user-imported candidate fonts.
// Builds WeaselUI/d2d.cpp against a temporary EndfieldIME user-data directory
// so the test never touches the real profile, the system font directory or a
// system font registration. Exits with the number of failed assertions.

#include <windows.h>

#include <EndfieldCandidateFont.h>
#include <EndfieldAppearance.h>
#include <d2d.h>
#include <WeaselIPCData.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
fs::path g_user_data;
int g_total = 0;
int g_failed = 0;

void CheckImpl(bool ok, const char* expr, int line) {
  ++g_total;
  if (ok) {
    std::cout << "[PASS] " << expr << "  (line " << line << ")\n";
  } else {
    ++g_failed;
    std::cout << "[FAIL] " << expr << "  (line " << line << ")\n";
  }
}

void CheckEqImpl(long long actual, long long expected, const char* expr,
                 int line) {
  ++g_total;
  if (actual == expected) {
    std::cout << "[PASS] " << expr << " == " << expected << "  (line " << line
              << ")\n";
  } else {
    ++g_failed;
    std::cout << "[FAIL] " << expr << " expected " << expected << " but got "
              << actual << "  (line " << line << ")\n";
  }
}

#define CHECK(expr) CheckImpl((expr), #expr, __LINE__)
#define CHECK_EQ(actual, expected) \
  CheckEqImpl((long long)(actual), (long long)(expected), #actual, __LINE__)

void WriteText(const fs::path& path, const std::string& text) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  out.close();
}

fs::path FindSystemTtf() {
  WCHAR windows_dir[MAX_PATH] = {};
  if (!GetWindowsDirectoryW(windows_dir, MAX_PATH))
    return {};
  const fs::path fonts = fs::path(windows_dir) / L"Fonts";
  for (const wchar_t* name :
       {L"consola.ttf", L"segoeui.ttf", L"arial.ttf", L"tahoma.ttf",
        L"calibri.ttf", L"verdana.ttf"}) {
    const fs::path candidate = fonts / name;
    std::error_code ec;
    if (fs::is_regular_file(candidate, ec) && !ec)
      return candidate;
  }
  return {};
}

bool IsUnder(const fs::path& path, const fs::path& directory) {
  std::error_code ec;
  const auto canonical_path = fs::weakly_canonical(path, ec);
  if (ec)
    return false;
  const auto canonical_dir = fs::weakly_canonical(directory, ec);
  if (ec)
    return false;
  auto path_it = canonical_path.begin();
  for (auto dir_it = canonical_dir.begin(); dir_it != canonical_dir.end();
       ++dir_it, ++path_it) {
    if (path_it == canonical_path.end() || *path_it != *dir_it)
      return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// 1. Reserved alias contract: token only, never a path.
// ---------------------------------------------------------------------------
void TestAliases() {
  std::cout << "-- reserved alias --\n";
  const std::wstring token = L"0123456789abcdef";
  CHECK(weasel::endfield::IsCandidateFontToken(token));
  CHECK(!weasel::endfield::IsCandidateFontToken(L"0123456789ABCDEF"));
  CHECK(!weasel::endfield::IsCandidateFontToken(L"0123456789abcde"));
  CHECK(!weasel::endfield::IsCandidateFontToken(L"../../fonts/x"));
  CHECK(weasel::endfield::CandidateFontAlias(token) ==
        L"endfield-font:0123456789abcdef");
  CHECK(weasel::endfield::CandidateFontAlias(L"../../x").empty());

  std::wstring parsed;
  CHECK(weasel::endfield::ParseCandidateFontAlias(
      L"endfield-font:0123456789abcdef", parsed));
  CHECK(parsed == token);
  CHECK(!weasel::endfield::ParseCandidateFontAlias(
      L"endfield-font:0123456789abcde", parsed));
  CHECK(!weasel::endfield::ParseCandidateFontAlias(
      L"endfield-font:../../fonts/x", parsed));
  CHECK(!weasel::endfield::ParseCandidateFontAlias(L"Microsoft YaHei", parsed));
  CHECK(!weasel::endfield::IsCandidateFontAlias(L"Segoe UI"));
}

// ---------------------------------------------------------------------------
// 2. Import rejects missing, wrong-extension and non-font input.
// ---------------------------------------------------------------------------
void TestImportRejections() {
  std::cout << "-- import rejections --\n";
  weasel::endfield::CandidateFontInfo info;
  weasel::endfield::CandidateFontError error = weasel::endfield::CandidateFontError::kNone;

  CHECK(!weasel::endfield::ImportCandidateFont(
      g_user_data / L"does-not-exist.ttf", info, error));
  CHECK_EQ(static_cast<int>(error),
           static_cast<int>(weasel::endfield::CandidateFontError::kSourceMissing));

  const fs::path text_file = g_user_data / L"notes.txt";
  WriteText(text_file, "hello");
  CHECK(!weasel::endfield::ImportCandidateFont(text_file, info, error));
  CHECK_EQ(static_cast<int>(error),
           static_cast<int>(weasel::endfield::CandidateFontError::kUnsupportedType));

  const fs::path fake_font = g_user_data / L"fake.ttf";
  WriteText(fake_font, "this is not an sfnt font");
  CHECK(!weasel::endfield::ImportCandidateFont(fake_font, info, error));
  CHECK_EQ(static_cast<int>(error),
           static_cast<int>(weasel::endfield::CandidateFontError::kInvalidFont));
  CHECK(!fs::exists(weasel::endfield::CandidateFontStoreDir() /
                    (info.token + L".ttf")));
}

// ---------------------------------------------------------------------------
// 3. Store, query, label and selection.
// ---------------------------------------------------------------------------
void TestImportStoreQuery(const fs::path& source) {
  std::cout << "-- import/store/query --\n";
  weasel::endfield::CandidateFontInfo info;
  weasel::endfield::CandidateFontError error = weasel::endfield::CandidateFontError::kNone;
  CHECK(weasel::endfield::ImportCandidateFont(source, info, error));
  CHECK_EQ(static_cast<int>(error),
           static_cast<int>(weasel::endfield::CandidateFontError::kNone));
  CHECK(weasel::endfield::IsCandidateFontToken(info.token));
  CHECK(!info.family_name.empty());
  CHECK(IsUnder(info.path, weasel::endfield::CandidateFontStoreDir()));
  CHECK(IsUnder(info.path, g_user_data));
  CHECK(fs::is_regular_file(info.path));
  CHECK_EQ(info.path.stem().wstring() == info.token, true);
  CHECK(info.path.extension() == L".ttf" || info.path.extension() == L".otf");
  CHECK_EQ(fs::file_size(info.path),
           fs::file_size(source));

  // Re-importing the same bytes is idempotent and produces one store file.
  weasel::endfield::CandidateFontInfo again;
  CHECK(weasel::endfield::ImportCandidateFont(source, again, error));
  CHECK(again.token == info.token);
  CHECK(again.path == info.path);

  // A deduplicated import must not leave a staging file behind.
  size_t stored_files = 0;
  for (const auto& entry :
       fs::directory_iterator(weasel::endfield::CandidateFontStoreDir())) {
    if (entry.is_regular_file())
      ++stored_files;
  }
  CHECK_EQ(stored_files, 1);

  weasel::endfield::CandidateFontInfo queried;
  CHECK(weasel::endfield::QueryCandidateFont(info.token, queried));
  CHECK(queried.family_name == info.family_name);
  CHECK(queried.path == info.path);
  CHECK(!weasel::endfield::CandidateFontLabel(queried).empty());
  CHECK(weasel::endfield::CandidateFontLabel(queried).find(
            info.family_name) != std::wstring::npos);

  auto listed = weasel::endfield::ListCandidateFonts();
  bool listed_contains = false;
  for (const auto& entry : listed)
    listed_contains = listed_contains || entry.token == info.token;
  CHECK(listed_contains);

  CHECK(weasel::endfield::SaveCandidateFontSelection(info.token));
  const fs::path selection =
      g_user_data / weasel::endfield::kCandidateFontSelectionFile;
  CHECK(fs::is_regular_file(selection));
  std::wstring selected;
  CHECK(weasel::endfield::LoadCandidateFontSelection(selected));
  CHECK(selected == info.token);

  weasel::UIStyle style;
  style.font_face = L"Microsoft YaHei";
  style.label_font_face = L"Microsoft YaHei";
  CHECK(weasel::endfield::ApplyCandidateFontToStyle(style));
  CHECK(style.font_face == weasel::endfield::CandidateFontAlias(info.token));
  CHECK(style.label_font_face == L"Microsoft YaHei");

  CHECK(weasel::endfield::ResetCandidateFontSelection());
  CHECK(!fs::exists(selection));
  style.font_face = L"Microsoft YaHei";
  CHECK(!weasel::endfield::ApplyCandidateFontToStyle(style));
  CHECK(style.font_face == L"Microsoft YaHei");

  // Put the selection back for the D2D runtime test.
  CHECK(weasel::endfield::SaveCandidateFontSelection(info.token));
}

// ---------------------------------------------------------------------------
// 4. Malformed selection files have no side effect.
// ---------------------------------------------------------------------------
void TestSelectionValidation() {
  std::cout << "-- selection validation --\n";
  const fs::path selection =
      g_user_data / weasel::endfield::kCandidateFontSelectionFile;
  const std::vector<std::string> malformed = {
      "version: 2\nface: 0123456789abcdef\n",
      "version: 1\nface: ../../fonts/x\n",
      "version: 1\nface: 0123456789abcdef\nface: 0123456789abcdef\n",
      "face: 0123456789abcdef\n",
      "version: 1\nface: 0123456789ABCDEF\n",
      "version: one\n",
      "version: 1\nface: \xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\n",
  };
  for (const auto& text : malformed) {
    WriteText(selection, text);
    weasel::UIStyle style;
    style.font_face = L"Microsoft YaHei";
    std::wstring token = L"stale";
    const bool loaded = weasel::endfield::LoadCandidateFontSelection(token);
    CHECK(!loaded);
    CHECK(token.empty());
    CHECK(!weasel::endfield::ApplyCandidateFontToStyle(style));
    CHECK(style.font_face == L"Microsoft YaHei");
  }
  CHECK(weasel::endfield::ResetCandidateFontSelection());
}

// ---------------------------------------------------------------------------
// 5. Remove deletes the store file and clears a dangling selection.
// ---------------------------------------------------------------------------
void TestRemove(const fs::path& source) {
  std::cout << "-- remove --\n";
  weasel::endfield::CandidateFontInfo info;
  weasel::endfield::CandidateFontError error = weasel::endfield::CandidateFontError::kNone;
  CHECK(weasel::endfield::ImportCandidateFont(source, info, error));
  CHECK(weasel::endfield::SaveCandidateFontSelection(info.token));
  CHECK(weasel::endfield::RemoveCandidateFont(info.token));
  CHECK(!weasel::endfield::QueryCandidateFont(info.token, info));
  std::wstring selected = L"stale";
  CHECK(weasel::endfield::LoadCandidateFontSelection(selected));
  CHECK(selected.empty());
}

// ---------------------------------------------------------------------------
// 6. Real candidate formats: private collection plus system fallback.
// ---------------------------------------------------------------------------
void TestD2DRuntime(const fs::path& source) {
  std::cout << "-- d2d candidate formats --\n";
  weasel::endfield::CandidateFontInfo info;
  weasel::endfield::CandidateFontError error = weasel::endfield::CandidateFontError::kNone;
  CHECK(weasel::endfield::ImportCandidateFont(source, info, error));
  const std::wstring alias =
      weasel::endfield::CandidateFontAlias(info.token);
  CHECK(!alias.empty());

  weasel::UIStyle style;
  style.font_face = alias;
  style.font_point = 16;
  style.label_font_face = L"Segoe UI";
  style.label_font_point = 10;
  style.comment_font_face = L"Segoe UI";
  style.comment_font_point = 10;
  style.layout_type = weasel::UIStyle::LAYOUT_HORIZONTAL;
  style.max_width = 480;
  style.linespacing = 20;
  style.baseline = 15;

  {
    weasel::D2D d2d(style);
    d2d.InitDirectWriteResources();
    CHECK(!!d2d.pTextFormat);
    CHECK(!!d2d.pPreeditFormat);
    CHECK(!!d2d.pLabelFormat);
    CHECK(!!d2d.pCommentFormat);
    CHECK(d2d.candidateFontFaces.find(info.token) !=
          d2d.candidateFontFaces.end());

    weasel::PtTextFormat format = d2d.GetOrCreateTextFormat(
        alias, 16, DWRITE_WORD_WRAPPING_NO_WRAP);
    CHECK(!!format);
    const UINT32 family_length = format->GetFontFamilyNameLength();
    CHECK(family_length > 0);
    std::wstring format_family(family_length + 1, L'\0');
    CHECK(SUCCEEDED(format->GetFontFamilyName(&format_family[0],
                                              family_length + 1)));
    format_family.resize(family_length);
    CHECK(format_family == info.family_name);
    SIZE size = {};
    d2d.GetTextSize(L"\u4e2d\u6587ABC", 5, format, &size);
    CHECK(size.cx > 0);
    CHECK(size.cy > 0);
  }

  // A token whose file disappeared (or a stale selection) must render with
  // the system fallback rather than failing candidate text.
  {
    weasel::UIStyle fallback_style = style;
    fallback_style.font_face = L"endfield-font:0000000000000000";
    weasel::D2D d2d(fallback_style);
    d2d.InitDirectWriteResources();
    CHECK(!!d2d.pTextFormat);
    SIZE size = {};
    d2d.GetTextSize(L"\u4e2d\u6587ABC", 5, d2d.pTextFormat, &size);
    CHECK(size.cx > 0);
    CHECK(size.cy > 0);
    CHECK(d2d.candidateFontFaces.empty());
  }

  // A plain system family keeps the historical path.
  {
    weasel::UIStyle system_style = style;
    system_style.font_face = L"Segoe UI";
    weasel::D2D d2d(system_style);
    d2d.InitDirectWriteResources();
    CHECK(!!d2d.pTextFormat);
    SIZE size = {};
    d2d.GetTextSize(L"\u4e2d\u6587ABC", 5, d2d.pTextFormat, &size);
    CHECK(size.cx > 0);
    CHECK(size.cy > 0);
  }

  // An unresolved alias must not poison the format cache: after the same
  // content is re-imported, the existing D2D resolves it on the next call.
  {
    weasel::endfield::CandidateFontInfo recovery;
    CHECK(weasel::endfield::ImportCandidateFont(source, recovery, error));
    CHECK(weasel::endfield::RemoveCandidateFont(recovery.token));
    weasel::UIStyle missing_style = style;
    missing_style.font_face =
        weasel::endfield::CandidateFontAlias(recovery.token);
    weasel::D2D d2d(missing_style);
    d2d.InitDirectWriteResources();
    CHECK(!!d2d.pTextFormat);
    CHECK(d2d.candidateFontFaces.empty());
    CHECK(weasel::endfield::ImportCandidateFont(source, recovery, error));
    weasel::PtTextFormat recovered = d2d.GetOrCreateTextFormat(
        missing_style.font_face, 16, DWRITE_WORD_WRAPPING_NO_WRAP);
    CHECK(!!recovered);
    CHECK(d2d.candidateFontFaces.find(recovery.token) !=
          d2d.candidateFontFaces.end());
  }

  // Deleting the store file while a renderer still holds the private
  // collection is the real settings-vs-server case; DWrite must not pin it.
  const fs::path stored_path = info.path;
  {
    weasel::D2D d2d(style);
    d2d.InitDirectWriteResources();
    CHECK(!!d2d.pTextFormat);
    CHECK(weasel::endfield::RemoveCandidateFont(info.token));
  }
  CHECK(!fs::exists(stored_path));
  CHECK(weasel::endfield::ResetCandidateFontSelection());
}

fs::path MakeTempUserData() {
  WCHAR temp[MAX_PATH] = {};
  if (!GetTempPathW(MAX_PATH, temp))
    return {};
  WCHAR unique[MAX_PATH] = {};
  if (!GetTempFileNameW(temp, L"efc", 0, unique))
    return {};
  const fs::path marker(unique);
  std::error_code ec;
  fs::remove(marker, ec);
  fs::create_directories(marker, ec);
  return ec ? fs::path() : marker;
}

}  // namespace

// The production link supplies this from RimeWithWeasel/WeaselUtility.cpp.
// The isolated test redirects every store/selection operation to a temp dir.
std::filesystem::path WeaselUserDataPath() {
  return g_user_data;
}

int main() {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  g_user_data = MakeTempUserData();
  if (g_user_data.empty()) {
    std::cout << "could not create a temporary user-data directory\n";
    return 1;
  }
  std::cout << "user data: " << g_user_data.u8string() << "\n";

  TestAliases();
  TestImportRejections();

  const fs::path source = FindSystemTtf();
  if (source.empty()) {
    std::cout << "[SKIP] no system TTF available for import/runtime checks\n";
  } else {
    std::cout << "source font: " << source.u8string() << "\n";
    TestImportStoreQuery(source);
    TestSelectionValidation();
    TestRemove(source);
    TestD2DRuntime(source);
  }

  std::cout << "\n" << (g_total - g_failed) << "/" << g_total
            << " assertions passed\n";
  // D2D caches the shared D3D/DWrite device set. Release it before COM is
  // uninitialized so the isolated process exits cleanly.
  weasel::DeviceResources::Get().Reset();
  CoUninitialize();

  std::error_code ec;
  fs::remove_all(g_user_data, ec);
  return g_failed;
}
