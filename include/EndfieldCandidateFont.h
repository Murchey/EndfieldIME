#pragma once
#ifndef ENDFIELD_CANDIDATE_FONT_H
#define ENDFIELD_CANDIDATE_FONT_H

// User-imported candidate fonts for EndfieldIME.
//
// Imported TTF/OTF files are copied into the EndfieldIME user-data directory
// and are never registered with the system font service. A UIStyle carries
// only a content token through a reserved alias:
//
//   endfield-font:<16 lowercase hex content token>
//
// No path ever travels in UIStyle. d2d resolves the token to the private font
// file, builds an IDWriteFontCollection from it, and uses the system font
// fallback for glyphs the imported face does not cover.
//
// The selected font is stored in a separate flat file
// (<user data>/endfield.font.yaml) so the legacy appearance preference file
// keeps its integer-only schema.
//
// This header is header-only on purpose: the settings UI and WeaselUI both use
// it without a new shared library target.

#include <windows.h>
#include <dwrite.h>
#include <dwrite_3.h>
#include <wrl/client.h>

#include <WeaselIPCData.h>
#include <WeaselUtility.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace weasel {
namespace endfield {

using Microsoft::WRL::ComPtr;

inline constexpr wchar_t kCandidateFontAliasPrefix[] = L"endfield-font:";
inline constexpr std::size_t kCandidateFontTokenLength = 16;
inline constexpr wchar_t kCandidateFontStoreDir[] = L"endfield-fonts";
inline constexpr wchar_t kCandidateFontSelectionFile[] = L"endfield.font.yaml";
// A single TTF/OTF face larger than this is rejected before it is copied.
inline constexpr std::uintmax_t kCandidateFontMaxBytes = 64ull * 1024ull * 1024ull;

enum class CandidateFontError {
  kNone = 0,
  kSourceMissing,
  kUnsupportedType,
  kTooLarge,
  kInvalidFont,
  kStoreUnavailable,
};

inline const wchar_t* CandidateFontErrorText(CandidateFontError error) noexcept {
  switch (error) {
    case CandidateFontError::kNone:
      return L"";
    case CandidateFontError::kSourceMissing:
      return L"The selected file does not exist.";
    case CandidateFontError::kUnsupportedType:
      return L"Only .ttf and .otf font files are supported.";
    case CandidateFontError::kTooLarge:
      return L"The font file is too large.";
    case CandidateFontError::kInvalidFont:
      return L"The file is not a valid font face.";
    case CandidateFontError::kStoreUnavailable:
      return L"The font could not be stored in the EndfieldIME user data.";
  }
  return L"";
}

struct CandidateFontInfo {
  std::wstring token;
  std::wstring family_name;
  std::wstring face_name;
  std::filesystem::path path;

  bool valid() const noexcept { return !token.empty() && !path.empty(); }
};

inline bool IsCandidateFontToken(std::wstring_view token) noexcept {
  if (token.size() != kCandidateFontTokenLength)
    return false;
  for (const wchar_t ch : token) {
    if (!((ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'f')))
      return false;
  }
  return true;
}

inline std::wstring CandidateFontAlias(std::wstring_view token) {
  if (!IsCandidateFontToken(token))
    return {};
  std::wstring alias(kCandidateFontAliasPrefix);
  alias.append(token);
  return alias;
}

inline bool ParseCandidateFontAlias(std::wstring_view face,
                                    std::wstring& token) {
  token.clear();
  const std::wstring_view prefix(kCandidateFontAliasPrefix);
  if (face.size() != prefix.size() + kCandidateFontTokenLength)
    return false;
  if (face.substr(0, prefix.size()) != prefix)
    return false;
  const std::wstring_view candidate = face.substr(prefix.size());
  if (!IsCandidateFontToken(candidate))
    return false;
  token.assign(candidate.data(), candidate.size());
  return true;
}

inline bool IsCandidateFontAlias(std::wstring_view face) noexcept {
  std::wstring token;
  return ParseCandidateFontAlias(face, token);
}

inline std::filesystem::path CandidateFontStoreDir(
    const std::filesystem::path& user_data_dir) {
  return user_data_dir / kCandidateFontStoreDir;
}

inline std::filesystem::path CandidateFontStoreDir() {
  return CandidateFontStoreDir(WeaselUserDataPath());
}

namespace candidate_font_detail {

inline std::wstring LowerAscii(std::wstring_view value) {
  std::wstring out;
  out.reserve(value.size());
  for (const wchar_t ch : value) {
    if (ch >= L'A' && ch <= L'Z')
      out.push_back(static_cast<wchar_t>(ch - L'A' + L'a'));
    else
      out.push_back(ch);
  }
  return out;
}

inline std::uint32_t ReadBigEndian32(const unsigned char* bytes) noexcept {
  return (static_cast<std::uint32_t>(bytes[0]) << 24) |
         (static_cast<std::uint32_t>(bytes[1]) << 16) |
         (static_cast<std::uint32_t>(bytes[2]) << 8) |
         static_cast<std::uint32_t>(bytes[3]);
}

// Returns the canonical extension the store should use. Collections and
// non-sfnt containers are rejected: the store accepts single-face TTF/OTF.
inline bool CandidateFontCanonicalExtension(const std::filesystem::path& path,
                                            std::wstring& extension) {
  const std::wstring source_extension = LowerAscii(path.extension().wstring());
  if (source_extension != L".ttf" && source_extension != L".otf")
    return false;

  std::ifstream in(path, std::ios::binary);
  if (!in)
    return false;
  unsigned char header[4] = {};
  in.read(reinterpret_cast<char*>(header), sizeof(header));
  if (in.gcount() != static_cast<std::streamsize>(sizeof(header)))
    return false;
  const std::uint32_t tag = ReadBigEndian32(header);
  switch (tag) {
    case 0x4F54544Fu:  // 'OTTO'
      extension = L".otf";
      return true;
    case 0x00010000u:  // TrueType 1.0
    case 0x74727565u:  // 'true'
    case 0x74797031u:  // 'typ1'
      extension = L".ttf";
      return true;
    default:
      return false;
  }
}

inline bool LocalizedString(IDWriteLocalizedStrings* strings,
                            std::wstring& value) {
  value.clear();
  if (!strings || strings->GetCount() == 0)
    return false;
  UINT32 index = 0;
  BOOL exists = FALSE;
  if (FAILED(strings->FindLocaleName(L"en-us", &index, &exists)) || !exists)
    index = 0;
  UINT32 length = 0;
  if (FAILED(strings->GetStringLength(index, &length)) || length == 0 ||
      length > 512)
    return false;
  std::vector<wchar_t> buffer(static_cast<std::size_t>(length) + 1, L'\0');
  if (FAILED(strings->GetString(index, buffer.data(), length + 1)))
    return false;
  value.assign(buffer.data(), length);
  return true;
}

// Extracts the first face of a TTF/OTF through DWrite. This is the validation
// gate for both import and query: a file must yield a loadable face with a
// family name and sane design metrics before it is accepted.
inline bool ReadFontFaceNames(const std::filesystem::path& path,
                              std::wstring& family_name,
                              std::wstring& face_name) {
  family_name.clear();
  face_name.clear();

  std::error_code ec;
  const auto absolute_path = std::filesystem::absolute(path, ec);
  const std::filesystem::path& font_path = ec ? path : absolute_path;

  ComPtr<IDWriteFactory> factory;
  if (FAILED(DWriteCreateFactory(
          DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
          reinterpret_cast<IUnknown**>(factory.ReleaseAndGetAddressOf()))))
    return false;

  ComPtr<IDWriteFontFile> font_file;
  if (FAILED(factory->CreateFontFileReference(
          font_path.c_str(), nullptr, font_file.ReleaseAndGetAddressOf())))
    return false;

  BOOL supported = FALSE;
  DWRITE_FONT_FILE_TYPE file_type = DWRITE_FONT_FILE_TYPE_UNKNOWN;
  DWRITE_FONT_FACE_TYPE face_type = DWRITE_FONT_FACE_TYPE_UNKNOWN;
  UINT32 face_count = 0;
  if (FAILED(font_file->Analyze(&supported, &file_type, &face_type,
                                &face_count)) ||
      !supported || face_count == 0)
    return false;

  // CreateFontFace validates that the sfnt tables really form a face.
  IDWriteFontFile* files[] = {font_file.Get()};
  ComPtr<IDWriteFontFace> raw_face;
  if (FAILED(factory->CreateFontFace(
          face_type, 1, files, 0, DWRITE_FONT_SIMULATIONS_NONE,
          raw_face.ReleaseAndGetAddressOf())))
    return false;
  DWRITE_FONT_METRICS metrics = {};
  raw_face->GetMetrics(&metrics);
  if (metrics.designUnitsPerEm == 0)
    return false;

  // A private collection is the supported way to read names from a font file
  // that is not installed. d2d reuses the same mechanism for rendering.
  ComPtr<IDWriteFactory3> factory3;
  if (FAILED(factory.As(&factory3)) || !factory3)
    return false;
  ComPtr<IDWriteFontSetBuilder> set_builder;
  if (FAILED(factory3->CreateFontSetBuilder(
          set_builder.ReleaseAndGetAddressOf())))
    return false;
  ComPtr<IDWriteFontFaceReference> face_reference;
  if (FAILED(factory3->CreateFontFaceReference(
          font_file.Get(), 0, DWRITE_FONT_SIMULATIONS_NONE,
          face_reference.ReleaseAndGetAddressOf())))
    return false;
  if (FAILED(set_builder->AddFontFaceReference(face_reference.Get())))
    return false;
  ComPtr<IDWriteFontSet> font_set;
  if (FAILED(set_builder->CreateFontSet(font_set.ReleaseAndGetAddressOf())))
    return false;
  ComPtr<IDWriteFontCollection1> collection;
  if (FAILED(factory3->CreateFontCollectionFromFontSet(
          font_set.Get(), collection.ReleaseAndGetAddressOf())) ||
      !collection || collection->GetFontFamilyCount() == 0)
    return false;

  ComPtr<IDWriteFontFamily> family;
  if (FAILED(collection->GetFontFamily(0, family.ReleaseAndGetAddressOf())))
    return false;
  ComPtr<IDWriteLocalizedStrings> names;
  if (FAILED(family->GetFamilyNames(names.ReleaseAndGetAddressOf())))
    return false;
  LocalizedString(names.Get(), family_name);
  if (family_name.empty())
    return false;

  ComPtr<IDWriteFont> font;
  if (FAILED(family->GetFont(0, font.ReleaseAndGetAddressOf())))
    return false;
  if (SUCCEEDED(font->GetFaceNames(names.ReleaseAndGetAddressOf())))
    LocalizedString(names.Get(), face_name);
  return true;
}

inline std::uint64_t Fnv1aUpdate(std::uint64_t hash,
                                 const char* data,
                                 std::size_t size) noexcept {
  constexpr std::uint64_t kPrime = 1099511628211ull;
  for (std::size_t i = 0; i < size; ++i) {
    hash ^= static_cast<unsigned char>(data[i]);
    hash *= kPrime;
  }
  return hash;
}

inline std::wstring TokenFromHash(std::uint64_t hash) {
  std::wstring token(kCandidateFontTokenLength, L'0');
  for (std::size_t i = 0; i < kCandidateFontTokenLength; ++i) {
    const auto digit = static_cast<unsigned>(hash & 0xFu);
    token[kCandidateFontTokenLength - 1 - i] =
        digit < 10 ? static_cast<wchar_t>(L'0' + digit)
                  : static_cast<wchar_t>(L'a' + digit - 10);
    hash >>= 4;
  }
  return token;
}

inline bool HashFile(const std::filesystem::path& path, std::uint64_t& hash) {
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return false;
  hash = 14695981039346656037ull;
  std::array<char, 64 * 1024> buffer = {};
  while (in) {
    in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const auto count = in.gcount();
    if (count <= 0)
      break;
    hash = Fnv1aUpdate(hash, buffer.data(), static_cast<std::size_t>(count));
  }
  return in.eof() && !in.bad();
}

inline bool CandidateFontPathForToken(std::wstring_view token,
                                      std::filesystem::path& path) {
  path.clear();
  if (!IsCandidateFontToken(token))
    return false;
  const auto dir = CandidateFontStoreDir();
  for (const wchar_t* extension : {L".ttf", L".otf"}) {
    std::wstring file_name(token);
    file_name.append(extension);
    const auto candidate = dir / file_name;
    std::error_code ec;
    if (std::filesystem::is_regular_file(candidate, ec) && !ec) {
      path = candidate;
      return true;
    }
  }
  return false;
}

inline bool QueryInfo(std::wstring_view token, CandidateFontInfo& info) {
  info = {};
  std::filesystem::path path;
  if (!CandidateFontPathForToken(token, path))
    return false;
  std::wstring family_name, face_name;
  if (!ReadFontFaceNames(path, family_name, face_name))
    return false;
  info.token.assign(token);
  info.family_name = std::move(family_name);
  info.face_name = std::move(face_name);
  info.path = std::move(path);
  return true;
}

inline void CleanupTemp(const std::filesystem::path& temp) {
  if (temp.empty())
    return;
  std::error_code ec;
  std::filesystem::remove(temp, ec);
}

}  // namespace candidate_font_detail

inline bool ImportCandidateFont(const std::filesystem::path& source,
                                CandidateFontInfo& info,
                                CandidateFontError& error) {
  using namespace candidate_font_detail;
  info = {};
  error = CandidateFontError::kNone;

  std::error_code ec;
  if (!std::filesystem::is_regular_file(source, ec) || ec) {
    error = CandidateFontError::kSourceMissing;
    return false;
  }

  std::wstring canonical_extension;
  if (!CandidateFontCanonicalExtension(source, canonical_extension)) {
    const std::wstring source_extension =
        LowerAscii(source.extension().wstring());
    error = (source_extension == L".ttf" || source_extension == L".otf")
                ? CandidateFontError::kInvalidFont
                : CandidateFontError::kUnsupportedType;
    return false;
  }

  const auto source_size = std::filesystem::file_size(source, ec);
  if (ec) {
    error = CandidateFontError::kSourceMissing;
    return false;
  }
  if (source_size == 0) {
    error = CandidateFontError::kInvalidFont;
    return false;
  }
  if (source_size > kCandidateFontMaxBytes) {
    error = CandidateFontError::kTooLarge;
    return false;
  }

  const auto store_dir = CandidateFontStoreDir();
  std::filesystem::create_directories(store_dir, ec);
  if (ec) {
    error = CandidateFontError::kStoreUnavailable;
    return false;
  }

  WCHAR temp_name[MAX_PATH] = {};
  if (!GetTempFileNameW(store_dir.c_str(), L"efc", 0, temp_name)) {
    error = CandidateFontError::kStoreUnavailable;
    return false;
  }
  const std::filesystem::path temp_path(temp_name);

  std::uint64_t hash = 14695981039346656037ull;
  std::uintmax_t total = 0;
  {
    std::ifstream in(source, std::ios::binary);
    std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
    if (!in || !out) {
      CleanupTemp(temp_path);
      error = CandidateFontError::kStoreUnavailable;
      return false;
    }
    std::array<char, 64 * 1024> buffer = {};
    while (in) {
      in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
      const auto count = in.gcount();
      if (count <= 0)
        break;
      total += static_cast<std::uintmax_t>(count);
      if (total > kCandidateFontMaxBytes) {
        CleanupTemp(temp_path);
        error = CandidateFontError::kTooLarge;
        return false;
      }
      hash = Fnv1aUpdate(hash, buffer.data(), static_cast<std::size_t>(count));
      out.write(buffer.data(), count);
      if (!out) {
        CleanupTemp(temp_path);
        error = CandidateFontError::kStoreUnavailable;
        return false;
      }
    }
    if (in.bad() || total != source_size) {
      CleanupTemp(temp_path);
      error = CandidateFontError::kStoreUnavailable;
      return false;
    }
    out.close();
    if (!out) {
      CleanupTemp(temp_path);
      error = CandidateFontError::kStoreUnavailable;
      return false;
    }
  }

  std::wstring family_name, face_name;
  if (!ReadFontFaceNames(temp_path, family_name, face_name)) {
    CleanupTemp(temp_path);
    error = CandidateFontError::kInvalidFont;
    return false;
  }

  const std::wstring token = TokenFromHash(hash);
  const auto destination = store_dir / (token + canonical_extension);

  bool destination_ready = false;
  if (std::filesystem::is_regular_file(destination, ec) && !ec) {
    std::uint64_t existing_hash = 0;
    destination_ready = HashFile(destination, existing_hash) && existing_hash == hash;
  }
  if (!destination_ready) {
    if (!MoveFileExW(temp_path.c_str(), destination.c_str(),
                     MOVEFILE_WRITE_THROUGH)) {
      const DWORD move_error = GetLastError();
      std::uint64_t existing_hash = 0;
      destination_ready =
          (move_error == ERROR_ALREADY_EXISTS || move_error == ERROR_FILE_EXISTS) &&
          HashFile(destination, existing_hash) && existing_hash == hash;
      if (!destination_ready) {
        CleanupTemp(temp_path);
        error = CandidateFontError::kStoreUnavailable;
        return false;
      }
    }
  }
  // A successful move consumes the temp file; a deduplicated import leaves it
  // behind, so always clear the staging path.
  CleanupTemp(temp_path);

  info.token = token;
  info.family_name = std::move(family_name);
  info.face_name = std::move(face_name);
  info.path = destination;
  return true;
}

inline bool QueryCandidateFont(std::wstring_view token, CandidateFontInfo& info) {
  return candidate_font_detail::QueryInfo(token, info);
}

// Resolve a token to its private store file without touching DWrite. Used by
// the appearance path and the renderer, which only need the immutable file.
inline bool CandidateFontPath(std::wstring_view token,
                              std::filesystem::path& path) {
  return candidate_font_detail::CandidateFontPathForToken(token, path);
}

inline std::vector<CandidateFontInfo> ListCandidateFonts() {
  std::vector<CandidateFontInfo> fonts;
  const auto store_dir = CandidateFontStoreDir();
  std::error_code ec;
  if (!std::filesystem::is_directory(store_dir, ec) || ec)
    return fonts;
  for (std::filesystem::directory_iterator it(store_dir, ec), end; !ec && it != end;
       it.increment(ec)) {
    const auto& entry = *it;
    if (!entry.is_regular_file(ec) || ec)
      continue;
    const std::wstring stem = entry.path().stem().wstring();
    const std::wstring extension = candidate_font_detail::LowerAscii(
        entry.path().extension().wstring());
    if (!IsCandidateFontToken(stem) ||
        (extension != L".ttf" && extension != L".otf"))
      continue;
    CandidateFontInfo info;
    if (QueryCandidateFont(stem, info))
      fonts.push_back(std::move(info));
  }
  std::sort(fonts.begin(), fonts.end(),
            [](const CandidateFontInfo& lhs, const CandidateFontInfo& rhs) {
              if (lhs.family_name != rhs.family_name)
                return lhs.family_name < rhs.family_name;
              return lhs.token < rhs.token;
            });
  return fonts;
}

inline std::wstring CandidateFontLabel(const CandidateFontInfo& info) {
  if (info.family_name.empty())
    return info.token;
  if (info.face_name.empty() || info.face_name == info.family_name)
    return info.family_name;
  return info.family_name + L" " + info.face_name;
}

inline bool LoadCandidateFontSelection(std::wstring& token) {
  token.clear();
  const auto path = WeaselUserDataPath() / kCandidateFontSelectionFile;
  std::error_code ec;
  if (!std::filesystem::exists(path, ec) || ec)
    return !ec;

  std::ifstream in(path, std::ios::binary);
  if (!in)
    return false;
  char payload[2049] = {};
  in.read(payload, sizeof(payload));
  if (in.bad() || in.gcount() >= static_cast<std::streamsize>(sizeof(payload)))
    return false;

  std::string text(payload, static_cast<std::size_t>(in.gcount()));
  std::istringstream lines(text);
  std::string line;
  int version = 0;
  bool seen_version = false;
  bool seen_face = false;
  std::wstring face;
  auto trim = [](std::string_view value) -> std::string_view {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
      return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
  };
  while (std::getline(lines, line)) {
    const auto value = trim(std::string_view(line).substr(0, line.find('#')));
    if (value.empty())
      continue;
    const auto colon = value.find(':');
    if (colon == std::string_view::npos)
      return false;
    const auto key = trim(value.substr(0, colon));
    const auto raw = trim(value.substr(colon + 1));
    if (key == "version") {
      if (seen_version || raw.empty())
        return false;
      const auto end = raw.data() + raw.size();
      const auto parsed = std::from_chars(raw.data(), end, version);
      if (parsed.ec != std::errc{} || parsed.ptr != end)
        return false;
      seen_version = true;
    } else if (key == "face") {
      if (seen_face)
        return false;
      seen_face = true;
      if (!raw.empty()) {
        if (raw.size() != kCandidateFontTokenLength)
          return false;
        std::wstring parsed;
        parsed.reserve(raw.size());
        for (const char ch : raw) {
          if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')))
            return false;
          parsed.push_back(static_cast<wchar_t>(ch));
        }
        face = std::move(parsed);
      }
    }
  }
  if (!seen_version || version != 1)
    return false;
  if (!face.empty() && !IsCandidateFontToken(face))
    return false;
  token = std::move(face);
  return true;
}

inline bool SaveCandidateFontSelection(std::wstring_view token) {
  if (!token.empty()) {
    CandidateFontInfo info;
    if (!QueryCandidateFont(token, info))
      return false;
  }
  const auto path = WeaselUserDataPath() / kCandidateFontSelectionFile;
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec)
    return false;
  WCHAR temp_name[MAX_PATH] = {};
  if (!GetTempFileNameW(path.parent_path().c_str(), L"eff", 0, temp_name))
    return false;
  const std::filesystem::path temp_path(temp_name);
  {
    std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
    if (!out) {
      candidate_font_detail::CleanupTemp(temp_path);
      return false;
    }
    out << "version: 1\n";
    if (!token.empty())
      out << "face: " << wstring_to_string(std::wstring(token), CP_UTF8) << '\n';
    out.close();
    if (!out) {
      candidate_font_detail::CleanupTemp(temp_path);
      return false;
    }
  }
  if (!MoveFileExW(temp_path.c_str(), path.c_str(),
                   MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING)) {
    candidate_font_detail::CleanupTemp(temp_path);
    return false;
  }
  return true;
}

inline bool ResetCandidateFontSelection() {
  const auto path = WeaselUserDataPath() / kCandidateFontSelectionFile;
  std::error_code ec;
  std::filesystem::remove(path, ec);
  return !ec;
}

inline bool RemoveCandidateFont(std::wstring_view token) {
  std::filesystem::path path;
  if (!candidate_font_detail::CandidateFontPathForToken(token, path))
    return false;
  std::error_code ec;
  const bool removed = std::filesystem::remove(path, ec);
  if (!removed || ec)
    return false;
  std::wstring selected;
  if (LoadCandidateFontSelection(selected) && selected == token)
    ResetCandidateFontSelection();
  return true;
}

inline bool ApplyCandidateFontToStyle(UIStyle& style,
                                      std::wstring_view token) {
  // Called from the appearance path, so only the token shape and file
  // presence are checked here. Import already validated the face; d2d keeps
  // its system fallback if the store file later becomes unreadable.
  if (!IsCandidateFontToken(token))
    return false;
  std::filesystem::path path;
  if (!CandidateFontPath(token, path))
    return false;
  style.font_face = CandidateFontAlias(token);
  return !style.font_face.empty();
}

inline bool ApplyCandidateFontToStyle(UIStyle& style) {
  std::wstring token;
  if (!LoadCandidateFontSelection(token) || token.empty())
    return false;
  return ApplyCandidateFontToStyle(style, token);
}

}  // namespace endfield
}  // namespace weasel

#endif  // ENDFIELD_CANDIDATE_FONT_H
