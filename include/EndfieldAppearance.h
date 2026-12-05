#pragma once

#include <WeaselIPCData.h>
#include <WeaselUtility.h>
#include <charconv>
#include <fstream>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>

namespace weasel {

// Product-wide motion preference: 0 turns the Endfield motion off, 1 keeps
// only the short feedback transitions, 2 (default) plays the full sequence.
inline constexpr int kEndfieldMotionOff = 0;
inline constexpr int kEndfieldMotionLight = 1;
inline constexpr int kEndfieldMotionFull = 2;
inline constexpr int kEndfieldMotionDefault = kEndfieldMotionFull;

struct EndfieldAppearance {
  int theme = 1;       // Endfield / classic
  int color_mode = 1;  // System / Light / Dark, new profiles start light
  int font_point = 0;  // 0 inherits the Weasel style
  int layout = -1;     // -1 inherits the Weasel style
  bool contours = true;
  int motion = kEndfieldMotionDefault;
};

inline constexpr wchar_t kAppearanceFile[] = L"endfield.appearance.yaml";

inline int NormalizeEndfieldMotion(int motion) {
  if (motion < kEndfieldMotionOff)
    return kEndfieldMotionOff;
  return motion > kEndfieldMotionFull ? kEndfieldMotionFull : motion;
}

// The OS-wide "Show animations in Windows" switch. When the platform does not
// expose it the product default stays intact. Query it when a window opens,
// not from per-frame paint or layout code.
inline bool SystemAllowsEndfieldMotion() {
  BOOL animate = TRUE;
  if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0))
    return true;
  return animate != FALSE;
}

// Saved preference gated by the system switch. Turning animations off in
// Windows never rewrites the saved value; it only silences playback.
inline int EffectiveEndfieldMotion(int motion) {
  return SystemAllowsEndfieldMotion() ? NormalizeEndfieldMotion(motion)
                                      : kEndfieldMotionOff;
}

inline bool ValidEndfieldAppearance(const EndfieldAppearance& p) {
  return (p.theme == 0 || p.theme == 1) && p.color_mode >= 0 &&
         p.color_mode <= 2 &&
         (p.font_point == 0 || (p.font_point >= 8 && p.font_point <= 72)) &&
         p.layout >= -1 && p.layout < UIStyle::LAYOUT_TYPE_LAST &&
         p.motion >= kEndfieldMotionOff && p.motion <= kEndfieldMotionFull;
}

// This product-specific file only uses a flat mapping of integer scalars.
// Read bounded input; unsupported versions and malformed values use defaults.
// A missing motion line keeps the full (2) default so files written by older
// builds stay valid.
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
  constexpr std::string_view keys[] = {"version",    "theme",
                                       "color_mode", "font_point",
                                       "layout",     "contours",
                                       "motion"};
  int* values[] = {&version,      &p.theme,  &p.color_mode,
                   &p.font_point, &p.layout, &contours,
                   &p.motion};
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
    for (unsigned i = 0; i < 7; ++i) {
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

// Writes the canonical flat mapping. Kept separate from the file plumbing so
// the round trip can be exercised without touching the user profile.
inline void WriteEndfieldAppearance(std::ostream& out,
                                    const EndfieldAppearance& p) {
  out << "version: 1\ntheme: " << p.theme
      << "\ncolor_mode: " << p.color_mode << "\nfont_point: " << p.font_point
      << "\nlayout: " << p.layout << "\ncontours: " << int(p.contours)
      << "\nmotion: " << p.motion << '\n';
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
  WriteEndfieldAppearance(out, p);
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

// high_contrast is injectable so tests can prove the system high-contrast
// path keeps the base palette, while production call sites keep the default.
inline void ApplyEndfieldAppearance(
    UIStyle& s,
    const EndfieldAppearance& p,
    bool system_dark,
    bool high_contrast = EndfieldHighContrast()) {
  s.endfield_theme = 0;
  s.endfield_contours = false;
  s.endfield_motion = kEndfieldMotionDefault;
  if (!ValidEndfieldAppearance(p))
    return;
  // Motion is a transport concern and stays available even when the Endfield
  // palette is not painted (classic theme or system high contrast). The
  // preference is palette-independent; which reveal a renderer paints for the
  // classic skin is its own explicit decision.
  s.endfield_motion = NormalizeEndfieldMotion(p.motion);
  if (p.theme != 1)
    return;
  if (p.font_point && s.font_point > 0)
    s.font_point = p.font_point;
  if (p.layout >= 0)
    s.layout_type = static_cast<UIStyle::LayoutType>(p.layout);
  if (high_contrast)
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

// One key/value pair of the "appearance" IPC action. The legacy appearance.v1
// key keeps its meaning (0 classic, 1 Endfield, 2 Endfield + contours); the
// motion key is additive, so old clients simply ignore it. Unknown keys are
// ignored for forward compatibility.
inline bool ApplyEndfieldAppearanceIPCEntry(UIStyle& s,
                                            std::wstring_view name,
                                            std::wstring_view value) {
  if (name == L"v1") {
    if (value != L"0" && value != L"1" && value != L"2")
      return true;
    s.endfield_theme = value != L"0";
    s.endfield_contours = value == L"2";
    return true;
  }
  if (name == L"motion") {
    if (value == L"0" || value == L"1" || value == L"2")
      s.endfield_motion = static_cast<int>(value[0] - L'0');
    return true;
  }
  return false;
}

// Body lines of the optional "appearance" IPC action for a given style.
// Returns empty for the historical default (no Endfield palette, full motion),
// so sessions that never touched the appearance keep emitting exactly the same
// traffic. A classic skin with a non-default motion still emits the action:
// appearance.v1=0 keeps old clients on the classic palette while the additive
// appearance.motion key carries the preference, which is palette-independent.
// appearance.v1 stays first for legacy parsers.
inline std::wstring EndfieldAppearanceIPCBody(const UIStyle& s) {
  const int motion = NormalizeEndfieldMotion(s.endfield_motion);
  if (!s.endfield_theme && motion == kEndfieldMotionDefault)
    return {};
  std::wstring body = L"appearance.v1=";
  body += s.endfield_theme ? (s.endfield_contours ? L'2' : L'1') : L'0';
  body += L"\nappearance.motion=";
  body += static_cast<wchar_t>(L'0' + motion);
  body += L'\n';
  return body;
}

}  // namespace weasel
