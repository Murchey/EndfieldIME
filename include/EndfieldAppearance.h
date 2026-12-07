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

// Page size patch range for Rime's menu/page_size. Zero means "follow the
// deployed configuration"; only 1..9 are patched.
inline constexpr int kEndfieldCandidateCountInherit = 0;
inline constexpr int kEndfieldCandidateCountMin = 1;
inline constexpr int kEndfieldCandidateCountMax = 9;

// Default selection accent per mode, 0xRRGGBB. Light panels paint this color
// as text, so they use amber (the neon tone is unreadable on white). Dark
// panels keep the skill's signal yellow, which is its intended surface.
inline constexpr int kEndfieldHighlightRgb = 0xeead00;      // light default
inline constexpr int kEndfieldHighlightDarkRgb = 0xfffa00;  // dark default

// The neon accent shipped before the light-mode contrast fix. Light mode
// remaps it so profiles that never customized the color stay readable.
inline constexpr unsigned kLegacyEndfieldHighlightRgb = 0xfffa00u;

inline bool ValidEndfieldCandidateCount(int count) {
  return count == kEndfieldCandidateCountInherit ||
         (count >= kEndfieldCandidateCountMin &&
          count <= kEndfieldCandidateCountMax);
}

inline bool EndfieldFullscreenLayout(const UIStyle& s) {
  return s.layout_type == UIStyle::LAYOUT_VERTICAL_FULLSCREEN ||
         s.layout_type == UIStyle::LAYOUT_HORIZONTAL_FULLSCREEN ||
         s.layout_type == UIStyle::LAYOUT_VERTICAL_TEXT_FULLSCREEN;
}

struct EndfieldAppearance {
  int theme = 1;       // Endfield / classic
  int color_mode = 2;  // System / Light / Dark, new profiles start dark
  int font_point = 0;  // 0 inherits the Weasel style
  int layout = UIStyle::LAYOUT_HORIZONTAL;  // -1 inherits the scheme style
  bool contours = true;
  int motion = kEndfieldMotionDefault;
  // Product-wide inline preedit switch, on by default. It is authoritative in
  // both directions: turning it off clears a true base style or schema value
  // too, so the visible switch and the composition path can never disagree.
  // app_options still win per application and password fields are suppressed
  // by the client.
  bool inline_preedit = true;
  // Highlight the current candidate with text color only: no background plate,
  // no border and no mark. The choice is encoded in the existing serialized
  // UIStyle color fields below, so the wire format and renderer stay unchanged.
  bool text_only_highlight = true;
  // 0xRRGGBB selection accent, one per mode. Both drive the candidate plate
  // and, with text_only_highlight, the selected text color.
  int highlight_rgb = kEndfieldHighlightRgb;           // light panels
  int highlight_rgb_dark = kEndfieldHighlightDarkRgb;  // dark panels
  // Rime menu/page_size patch: 0 follows the deployed configuration (no patch),
  // 1..9 writes patch/menu/page_size into default.custom.yaml.
  int candidate_count = 7;
  int candidate_spacing = 10;  // Logical pixels, scaled with candidate DPI.
  // Collect aggregate input statistics. Turning it off stops new recording;
  // the aggregate rows already on disk are kept.
  bool input_stats_enabled = true;
  // Internal bookkeeping for that patch, never shown by a settings surface:
  // which value this product wrote and which user-authored value it replaced.
  // A count of 0 restores the captured value (or removes only our own key) so
  // an independent patch is never destroyed.
  int page_size_owned = 0;
  int page_size_previous = -1;
  int page_size_applied = -1;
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
         p.motion >= kEndfieldMotionOff && p.motion <= kEndfieldMotionFull &&
         p.highlight_rgb >= 0 && p.highlight_rgb <= 0xffffff &&
         p.highlight_rgb_dark >= 0 && p.highlight_rgb_dark <= 0xffffff &&
         ValidEndfieldCandidateCount(p.candidate_count) &&
         p.candidate_spacing >= 0 && p.candidate_spacing <= 40 &&
         (p.page_size_owned == 0 || p.page_size_owned == 1) &&
         p.page_size_previous >= -1 && p.page_size_previous <= 999 &&
         p.page_size_applied >= -1 &&
         p.page_size_applied <= kEndfieldCandidateCountMax;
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
  int version = 0, contours = 1, inline_preedit = 1, text_only_highlight = 1;
  int input_stats_enabled = 1;
  unsigned seen = 0;
  // New keys are optional so files written by older builds keep their former
  // meaning; old builds ignore these keys in the same way.
  constexpr std::string_view keys[] = {
      "version",       "theme",      "color_mode",     "font_point",
      "layout",        "contours",   "motion",         "inline_preedit",
      "text_only_highlight",         "highlight_rgb",  "candidate_count",
      "page_size_owned",             "page_size_previous",
      "page_size_applied",           "candidate_spacing",
      "input_stats_enabled",         "highlight_rgb_dark"};
  int* values[] = {&version,
                   &p.theme,
                   &p.color_mode,
                   &p.font_point,
                   &p.layout,
                   &contours,
                   &p.motion,
                   &inline_preedit,
                   &text_only_highlight,
                   &p.highlight_rgb,
                   &p.candidate_count,
                   &p.page_size_owned,
                   &p.page_size_previous,
                   &p.page_size_applied,
                   &p.candidate_spacing,
                   &input_stats_enabled,
                   &p.highlight_rgb_dark};
  constexpr unsigned kKeyCount = sizeof(keys) / sizeof(keys[0]);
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
    for (unsigned i = 0; i < kKeyCount; ++i) {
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
  if (inline_preedit < 0 || inline_preedit > 1 ||
      text_only_highlight < 0 || text_only_highlight > 1 || version != 1 ||
      !ValidEndfieldAppearance(p) || contours < 0 || contours > 1 ||
      input_stats_enabled < 0 || input_stats_enabled > 1)
    return {};
  p.contours = contours != 0;
  p.inline_preedit = inline_preedit != 0;
  p.text_only_highlight = text_only_highlight != 0;
  p.input_stats_enabled = input_stats_enabled != 0;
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
      << "\nmotion: " << p.motion
      << "\ninline_preedit: " << int(p.inline_preedit)
      << "\ntext_only_highlight: " << int(p.text_only_highlight)
      << "\nhighlight_rgb: " << p.highlight_rgb
      << "\nhighlight_rgb_dark: " << p.highlight_rgb_dark
      << "\ncandidate_count: " << p.candidate_count
      << "\ncandidate_spacing: " << p.candidate_spacing
      << "\npage_size_owned: " << p.page_size_owned
      << "\npage_size_previous: " << p.page_size_previous
      << "\npage_size_applied: " << p.page_size_applied
      << "\ninput_stats_enabled: " << int(p.input_stats_enabled) << '\n';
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

// Inverse of EndfieldAbgr for the appearance IPC body: 0xAABBGGRR -> 0xRRGGBB.
inline constexpr unsigned EndfieldRgbFromAbgr(int color) {
  return ((static_cast<unsigned>(color) & 0xffu) << 16) |
         (static_cast<unsigned>(color) & 0xff00u) |
         ((static_cast<unsigned>(color) >> 16) & 0xffu);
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
  s.endfield_text_only_highlight = false;
  s.endfield_highlight_color = 0;
  if (!ValidEndfieldAppearance(p))
    return;
  // Motion is a transport concern and stays available even when the Endfield
  // palette is not painted (classic theme or system high contrast). The
  // preference is palette-independent; which reveal a renderer paints for the
  // classic skin is its own explicit decision.
  s.endfield_motion = NormalizeEndfieldMotion(p.motion);
  s.candidate_spacing = p.candidate_spacing;
  if (p.theme == 1) {
    if (p.font_point && s.font_point > 0)
      s.font_point = p.font_point;
    if (p.layout >= 0)
      s.layout_type = static_cast<UIStyle::LayoutType>(p.layout);
  }
  // Inline preedit is a product preference, so this switch decides the real
  // composition path independently of the palette. It must set both states:
  // an additive rule left a true weasel.yaml or schema value in place when the
  // user turned the switch off, which made the switch look inverted.
  // Fullscreen layouts keep their own rule that inline preedit is unsupported.
  s.inline_preedit = p.inline_preedit && !EndfieldFullscreenLayout(s);
  if (p.theme != 1)
    return;
  if (high_contrast)
    return;

  const bool dark = p.color_mode == 2 || (p.color_mode == 0 && system_dark);
  const auto ink = EndfieldAbgr(dark ? 0xedededu : 0x161616u);
  const auto secondary = EndfieldAbgr(dark ? 0xa3a3a3u : 0x5c5c5cu);
  const auto chip = EndfieldAbgr(dark ? 0x2e2e2eu : 0xe4e4e0u);
  // Each mode has its own selection accent: amber on light panels (the skill
  // forbids yellow text on white), the skill's signal yellow on dark panels.
  // The light slot keeps the legacy migration: profiles written before the
  // neon contrast fix still store #FFFA00 there and would be unreadable.
  int signal_rgb = dark ? p.highlight_rgb_dark : p.highlight_rgb;
  if (!dark && static_cast<unsigned>(signal_rgb) == kLegacyEndfieldHighlightRgb)
    signal_rgb = kEndfieldHighlightRgb;
  const auto signal = EndfieldAbgr(static_cast<unsigned>(signal_rgb));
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
  // Text-only highlighting is an explicit render choice, not a palette
  // rewrite: the panel skips the plate, the border and the mark and paints the
  // selected text with the accent. Keeping the palette intact means turning the
  // option off restores the scheme exactly, and high contrast (which returned
  // above) keeps the system colors.
  if (p.text_only_highlight) {
    s.endfield_text_only_highlight = true;
    // The selected text uses the same per-mode accent as the plate.
    s.endfield_highlight_color = signal;
  }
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
  if (name == L"text_only") {
    if (value == L"0" || value == L"1")
      s.endfield_text_only_highlight = value == L"1";
    return true;
  }
  if (name == L"highlight") {
    // Decimal 0xRRGGBB; reject anything that is not a bounded digit run.
    unsigned rgb = 0;
    bool valid = !value.empty();
    for (const wchar_t digit : value) {
      if (digit < L'0' || digit > L'9') {
        valid = false;
        break;
      }
      rgb = rgb * 10 + static_cast<unsigned>(digit - L'0');
      if (rgb > 0xffffffu) {
        valid = false;
        break;
      }
    }
    if (valid)
      s.endfield_highlight_color = EndfieldAbgr(rgb);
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
  // The overlay fields are outside the archive, so the text-only choice needs
  // its own additive keys. Only emit them when active: the historical body
  // stays byte-for-byte identical for sessions that never enabled the option.
  if (s.endfield_text_only_highlight) {
    body += L"appearance.text_only=1\nappearance.highlight=";
    body += std::to_wstring(EndfieldRgbFromAbgr(s.endfield_highlight_color));
    body += L'\n';
  }
  return body;
}

}  // namespace weasel
