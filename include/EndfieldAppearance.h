#pragma once

#include <WeaselIPCData.h>
#include <WeaselUtility.h>
#include <charconv>
#include <fstream>
#include <string_view>

namespace weasel {

struct EndfieldAppearance {
  int theme = 1;       // Endfield / classic
  int color_mode = 0;  // System / Light / Dark
  int font_point = 0;  // 0 inherits the Weasel style
  int layout = -1;     // -1 inherits the Weasel style
  bool contours = true;
};

inline constexpr wchar_t kAppearanceFile[] = L"endfield.appearance.yaml";
inline constexpr float kContourMinPoint = 22.0f;

inline bool ValidEndfieldAppearance(const EndfieldAppearance& p) {
  return (p.theme == 0 || p.theme == 1) && p.color_mode >= 0 &&
         p.color_mode <= 2 &&
         (p.font_point == 0 || (p.font_point >= 8 && p.font_point <= 72)) &&
         p.layout >= -1 && p.layout < UIStyle::LAYOUT_TYPE_LAST;
}

// This product-specific file only uses a flat mapping of integer scalars.
// Read bounded input; unsupported versions and malformed values use defaults.
inline EndfieldAppearance ReadEndfieldAppearance(std::istream& in) {
  char payload[2049] = {};
  in.read(payload, sizeof(payload));
  if (in.bad() || in.gcount() >= sizeof(payload))
    return {};
  std::istringstream lines(
      std::string(payload, static_cast<size_t>(in.gcount())));
  EndfieldAppearance p;
  int version = 0, contours = 1;
  unsigned seen = 0;
  constexpr std::string_view keys[] = {"version",    "theme",  "color_mode",
                                       "font_point", "layout", "contours"};
  int* values[] = {&version,      &p.theme,  &p.color_mode,
                   &p.font_point, &p.layout, &contours};
  auto trim = [](std::string_view v) -> std::string_view {
    const auto first = v.find_first_not_of(" \t\r");
    if (first == v.npos)
      return {};
    return v.substr(first, v.find_last_not_of(" \t\r") - first + 1);
  };
  std::string line;
  while (std::getline(lines, line)) {
    const auto v = trim(std::string_view(line).substr(0, line.find('#')));
    if (v.empty())
      continue;
    const auto colon = v.find(':');
    if (colon == v.npos)
      return {};
    const auto key = trim(v.substr(0, colon));
    const auto value = trim(v.substr(colon + 1));
    for (unsigned i = 0; i < 6; ++i) {
      if (keys[i] != key)
        continue;
      if ((seen & (1u << i)) || value.empty())
        return {};
      const auto end = value.data() + value.size();
      const auto result = std::from_chars(value.data(), end, *values[i]);
      if (result.ec != std::errc{} || result.ptr != end)
        return {};
      seen |= 1u << i;
      break;
    }
  }
  if (version != 1 || !ValidEndfieldAppearance(p) || contours < 0 ||
      contours > 1)
    return {};
  p.contours = contours != 0;
  return p;
}

inline EndfieldAppearance LoadEndfieldAppearance() {
  std::ifstream in(WeaselUserDataPath() / kAppearanceFile, std::ios::binary);
  return in ? ReadEndfieldAppearance(in) : EndfieldAppearance{};
}

inline bool SaveEndfieldAppearance(const EndfieldAppearance& p,
                                   bool replace = true) {
  if (!ValidEndfieldAppearance(p))
    return false;
  const auto path = WeaselUserDataPath() / kAppearanceFile;
  // Unique sibling to avoid competing with a manual edit or crashed writer.
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec)
    return false;
  WCHAR temp[MAX_PATH] = {};
  if (!GetTempFileNameW(path.parent_path().c_str(), L"efi", 0, temp))
    return false;
  std::ofstream out(std::filesystem::path(temp),
                    std::ios::binary | std::ios::trunc);
  out << "version: 1\ntheme: " << p.theme << "\ncolor_mode: " << p.color_mode
      << "\nfont_point: " << p.font_point << "\nlayout: " << p.layout
      << "\ncontours: " << int(p.contours) << '\n';
  out.close();
  if (out && MoveFileExW(temp, path.c_str(),
                         MOVEFILE_WRITE_THROUGH |
                             (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
    return true;
  DeleteFileW(temp);
  return false;
}

inline bool EndfieldHighContrast() {
  HIGHCONTRASTW high_contrast = {};
  high_contrast.cbSize = sizeof(high_contrast);
  return SystemParametersInfoW(SPI_GETHIGHCONTRAST, high_contrast.cbSize,
                               &high_contrast, 0) &&
         (high_contrast.dwFlags & HCF_HIGHCONTRASTON);
}

inline constexpr int EndfieldAbgr(unsigned rgb) {
  return static_cast<int>(0xff000000u | ((rgb & 0xffu) << 16) |
                          (rgb & 0xff00u) | ((rgb >> 16) & 0xffu));
}

inline void ApplyEndfieldAppearance(UIStyle& s,
                                    const EndfieldAppearance& p,
                                    bool system_dark) {
  s.endfield_theme = 0;
  s.endfield_contours = false;
  if (p.theme != 1 || !ValidEndfieldAppearance(p))
    return;
  if (p.font_point && s.font_point > 0)
    s.font_point = p.font_point;
  if (p.layout >= 0)
    s.layout_type = static_cast<UIStyle::LayoutType>(p.layout);
  if (EndfieldHighContrast())
    return;

  const bool dark = p.color_mode == 2 || (p.color_mode == 0 && system_dark);
  const auto ink = EndfieldAbgr(dark ? 0xedededu : 0x161616u);
  const auto secondary = EndfieldAbgr(dark ? 0xa3a3a3u : 0x5c5c5cu);
  const auto chip = EndfieldAbgr(dark ? 0x2e2e2eu : 0xe4e4e0u);
  const auto signal = EndfieldAbgr(0xfffa00u);
  const auto on_signal = EndfieldAbgr(0x161616u);
  s.endfield_theme = 1;
  s.endfield_contours = p.contours;
  s.back_color = EndfieldAbgr(dark ? 0x222222u : 0xf4f4f2u);
  s.border_color = EndfieldAbgr(dark ? 0x353535u : 0xd9d9d6u);
  s.text_color = s.candidate_text_color = ink;
  s.label_text_color = s.comment_text_color = secondary;
  s.hilited_text_color = ink;
  s.hilited_back_color = chip;
  s.hilited_candidate_back_color = signal;
  s.hilited_candidate_text_color = s.hilited_label_text_color =
      s.hilited_comment_text_color = s.hilited_mark_color = on_signal;
  s.candidate_back_color = s.candidate_border_color =
      s.hilited_candidate_border_color = 0;
  s.shadow_color = s.hilited_shadow_color = s.candidate_shadow_color =
      s.hilited_candidate_shadow_color = 0;
  // Preserve disabled pagination and candidate labels from the base theme.
  if (s.prevpage_color & 0xff000000u)
    s.prevpage_color = ink;
  if (s.nextpage_color & 0xff000000u)
    s.nextpage_color = ink;
  s.border = 1;
  s.round_corner = s.round_corner_ex = 0;
  s.shadow_radius = s.shadow_offset_x = s.shadow_offset_y = 0;
}

}  // namespace weasel
