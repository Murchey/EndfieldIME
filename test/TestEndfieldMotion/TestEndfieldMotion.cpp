// TestEndfieldMotion.cpp : preference, wire-format and legacy-compatibility
// checks for the Endfield motion setting. Standalone console test; exits with
// the number of failed assertions.

#include <windows.h>

#include <EndfieldAppearance.h>
#include <ResponseParser.h>
#include <WeaselIPCData.h>

#include <boost/archive/text_wiarchive.hpp>
#include <boost/archive/text_woarchive.hpp>

#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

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
  CheckEqImpl((actual), (expected), #actual, __LINE__)

weasel::EndfieldAppearance ParseAppearance(const std::string& text) {
  std::istringstream in(text);
  return weasel::ReadEndfieldAppearance(in);
}

// The reader shipped before the motion key existed: six scalar keys and the
// same whole-struct validation. Kept as a second implementation so the new
// writer is checked against the old contract, not against a hand-rolled scan.
weasel::EndfieldAppearance LegacyReadAppearance(const std::string& text) {
  std::istringstream in(text);
  char payload[2049] = {};
  in.read(payload, sizeof(payload));
  if (in.bad() || in.gcount() >= sizeof(payload))
    return {};
  std::istringstream lines(
      std::string(payload, static_cast<size_t>(in.gcount())));
  weasel::EndfieldAppearance p;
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
  if (version != 1 || !weasel::ValidEndfieldAppearance(p) || contours < 0 ||
      contours > 1)
    return {};
  p.contours = contours != 0;
  return p;
}

std::wstring SerializeStyle(const weasel::UIStyle& style) {
  std::wstringstream ss;
  {
    boost::archive::text_woarchive oa(ss);
    oa << style;
  }
  return ss.str();
}

// Old clients serialize/deserialize the same field list; landing the archive
// on a prepopulated object proves the archive itself carries no new field.
weasel::UIStyle DeserializeStyle(const std::wstring& text,
                                 weasel::UIStyle target) {
  std::wstringstream ss(text);
  {
    boost::archive::text_wiarchive ia(ss);
    ia >> target;
  }
  return target;
}

// The Styler shipped before the motion key: appearance.v1 only, then return.
void LegacyStylerStore(weasel::UIStyle& sty,
                       const std::vector<std::wstring>& key,
                       const std::wstring& value) {
  if (key[0] == L"appearance") {
    if (key.size() == 2 && key[1] == L"v1" &&
        (value == L"0" || value == L"1" || value == L"2")) {
      sty.endfield_theme = value != L"0";
      sty.endfield_contours = value == L"2";
    }
    return;
  }
  sty.endfield_theme = 0;
  sty.endfield_contours = false;
  std::wstringstream ss(value);
  boost::archive::text_wiarchive ia(ss);
  ia >> sty;
}

void FeedStyle(weasel::ResponseParser& parser, const std::wstring& archive) {
  parser.Feed(L"style=" + archive);
}

// ---------------------------------------------------------------------------
// 1. File format: old files read as full motion; new writer keeps version 1.
// ---------------------------------------------------------------------------
void TestAppearanceFileDefaults() {
  std::cout << "-- appearance file defaults --\n";
  weasel::EndfieldAppearance defaults;
  CHECK_EQ(defaults.motion, weasel::kEndfieldMotionFull);
  CHECK_EQ(defaults.theme, 1);
  CHECK_EQ(defaults.color_mode, 2);
  CHECK_EQ(defaults.layout, weasel::UIStyle::LAYOUT_HORIZONTAL);
  CHECK(defaults.contours);
  CHECK(defaults.inline_preedit);
  CHECK(defaults.text_only_highlight);
  CHECK(defaults.input_stats_enabled);
  CHECK_EQ(defaults.candidate_count, 7);
  CHECK_EQ(defaults.candidate_spacing, 10);
  for (int spacing : {0, 10, 40}) {
    const auto saved = ParseAppearance("version: 1\ncandidate_spacing: " +
                                       std::to_string(spacing) + "\n");
    CHECK_EQ(saved.candidate_spacing, spacing);
    weasel::UIStyle style;
    weasel::ApplyEndfieldAppearance(style, saved, false, false);
    CHECK_EQ(style.candidate_spacing, spacing);
  }
  CHECK_EQ(ParseAppearance("version: 1\ncandidate_spacing: 41\n").candidate_spacing, 10);
  CHECK_EQ(ParseAppearance("version: 1\ncandidate_spacing: -1\n").candidate_spacing, 10);
  const auto explicitly_off = ParseAppearance(
      "version: 1\ninline_preedit: 0\ntext_only_highlight: 0\ncandidate_count: 0\n");
  CHECK(!explicitly_off.inline_preedit);
  CHECK(!explicitly_off.text_only_highlight);
  CHECK(!ParseAppearance("version: 1\ninput_stats_enabled: 0\n")
             .input_stats_enabled);
  CHECK(ParseAppearance("version: 1\n").input_stats_enabled);
  CHECK_EQ(ParseAppearance("version: 1\n").highlight_rgb_dark,
           weasel::kEndfieldHighlightDarkRgb);
  {
    weasel::EndfieldAppearance split;
    split.highlight_rgb = 0x010203;
    split.highlight_rgb_dark = 0x040506;
    std::ostringstream written;
    weasel::WriteEndfieldAppearance(written, split);
    std::istringstream read_back(written.str());
    const auto parsed = weasel::ReadEndfieldAppearance(read_back);
    CHECK_EQ(parsed.highlight_rgb, 0x010203);
    CHECK_EQ(parsed.highlight_rgb_dark, 0x040506);
  }
  {
    weasel::EndfieldAppearance stats_off;
    stats_off.input_stats_enabled = false;
    std::ostringstream written;
    weasel::WriteEndfieldAppearance(written, stats_off);
    std::istringstream read_back(written.str());
    CHECK(!weasel::ReadEndfieldAppearance(read_back).input_stats_enabled);
  }
  CHECK_EQ(explicitly_off.candidate_count, 0);

  // File written before the motion key existed, legacy contours included.
  const auto old = ParseAppearance(
      "version: 1\n"
      "theme: 1\n"
      "color_mode: 0\n"
      "font_point: 14\n"
      "layout: 1\n"
      "contours: 1\n");
  CHECK_EQ(old.motion, 2);
  CHECK_EQ(old.theme, 1);
  CHECK_EQ(old.color_mode, 0);
  CHECK_EQ(old.font_point, 14);
  CHECK_EQ(old.layout, 1);
  CHECK(old.contours);

  // Same generation, contours explicitly disabled.
  const auto old_no_contours = ParseAppearance(
      "version: 1\n"
      "theme: 0\n"
      "color_mode: 2\n"
      "font_point: 0\n"
      "layout: -1\n"
      "contours: 0\n");
  CHECK_EQ(old_no_contours.motion, 2);
  CHECK_EQ(old_no_contours.theme, 0);
  CHECK_EQ(old_no_contours.color_mode, 2);
  CHECK(!old_no_contours.contours);
}

void TestAppearanceFileMotion() {
  std::cout << "-- appearance motion values --\n";
  const char* head =
      "version: 1\n"
      "theme: 1\n"
      "color_mode: 0\n"
      "font_point: 0\n"
      "layout: -1\n"
      "contours: 1\n";
  for (int motion = 0; motion <= 2; ++motion) {
    auto p = ParseAppearance(std::string(head) + "motion: " +
                             std::to_string(motion) + "\n");
    CHECK_EQ(p.motion, motion);
    CHECK_EQ(p.theme, 1);
    CHECK(p.contours);
  }
  auto commented = ParseAppearance(std::string(head) + "motion: 1   # light\n");
  CHECK_EQ(commented.motion, 1);

  // Malformed or duplicated new values fall back to the documented defaults,
  // same contract as every other scalar in this file.
  auto out_of_range = ParseAppearance(std::string(head) + "motion: 3\n");
  CHECK_EQ(out_of_range.motion, 2);
  auto negative = ParseAppearance(std::string(head) + "motion: -1\n");
  CHECK_EQ(negative.motion, 2);
  auto not_a_number = ParseAppearance(std::string(head) + "motion: fast\n");
  CHECK_EQ(not_a_number.motion, 2);
  auto duplicate = ParseAppearance(std::string(head) +
                                   "motion: 1\n"
                                   "motion: 2\n");
  CHECK_EQ(duplicate.motion, 2);
  auto future_version = ParseAppearance(
      "version: 2\n"
      "theme: 1\n"
      "color_mode: 0\n"
      "font_point: 0\n"
      "layout: -1\n"
      "contours: 1\n"
      "motion: 0\n");
  CHECK_EQ(future_version.motion, 2);

  // Unknown keys stay ignored so a newer build can add fields safely.
  auto unknown_key = ParseAppearance(std::string(head) +
                                     "motion: 0\n"
                                     "future_field: 7\n");
  CHECK_EQ(unknown_key.motion, 0);
}

void TestAppearanceWriterRoundTrip() {
  std::cout << "-- appearance writer round trip --\n";
  weasel::EndfieldAppearance p;
  p.theme = 0;
  p.color_mode = 2;
  p.font_point = 14;
  p.layout = 1;
  p.contours = false;
  p.motion = weasel::kEndfieldMotionLight;
  p.candidate_spacing = 23;

  std::ostringstream out;
  weasel::WriteEndfieldAppearance(out, p);
  const std::string text = out.str();
  CHECK(text.find("version: 1\n") == 0);
  CHECK(text.find("motion: 1\n") != std::string::npos);

  const auto q = ParseAppearance(text);
  CHECK_EQ(q.theme, 0);
  CHECK_EQ(q.color_mode, 2);
  CHECK_EQ(q.font_point, 14);
  CHECK_EQ(q.layout, 1);
  CHECK(!q.contours);
  CHECK_EQ(q.motion, 1);
  CHECK_EQ(q.candidate_spacing, 23);

  // An old reader (six scalar keys) accepts the file, ignores the added line
  // and still sees the same skin and contours. It cannot see motion.
  const auto old_reader = LegacyReadAppearance(text);
  CHECK_EQ(old_reader.theme, 0);
  CHECK_EQ(old_reader.color_mode, 2);
  CHECK_EQ(old_reader.font_point, 14);
  CHECK_EQ(old_reader.layout, 1);
  CHECK(!old_reader.contours);
  CHECK_EQ(old_reader.motion, weasel::kEndfieldMotionDefault);
}

// ---------------------------------------------------------------------------
// 2. System gates and effective level.
// ---------------------------------------------------------------------------
void TestMotionGates() {
  std::cout << "-- motion gates --\n";
  const bool system_allows = weasel::SystemAllowsEndfieldMotion();
  CHECK_EQ(weasel::NormalizeEndfieldMotion(-5), 0);
  CHECK_EQ(weasel::NormalizeEndfieldMotion(0), 0);
  CHECK_EQ(weasel::NormalizeEndfieldMotion(1), 1);
  CHECK_EQ(weasel::NormalizeEndfieldMotion(2), 2);
  CHECK_EQ(weasel::NormalizeEndfieldMotion(9), 2);
  CHECK_EQ(weasel::EffectiveEndfieldMotion(2), system_allows ? 2 : 0);
  CHECK_EQ(weasel::EffectiveEndfieldMotion(1), system_allows ? 1 : 0);
  CHECK_EQ(weasel::EffectiveEndfieldMotion(0), 0);
}

// ---------------------------------------------------------------------------
// 3. Applying the preference, including classic skin and high contrast.
// ---------------------------------------------------------------------------
void TestApplyAppearance() {
  std::cout << "-- apply appearance --\n";
  weasel::UIStyle base;
  base.back_color = 0x11223344;
  base.border = 5;
  base.font_point = 20;

  weasel::EndfieldAppearance p;
  p.theme = 1;
  p.layout = 1;
  p.contours = true;
  p.motion = 1;

  // Normal Endfield path.
  weasel::UIStyle styled = base;
  weasel::ApplyEndfieldAppearance(styled, p, false, false);
  CHECK_EQ(styled.endfield_theme, 1);
  CHECK(styled.endfield_contours);
  CHECK_EQ(styled.endfield_motion, 1);
  CHECK_EQ(styled.layout_type, weasel::UIStyle::LAYOUT_HORIZONTAL);
  CHECK(styled.back_color != 0x11223344);

  // System high contrast: no Endfield palette, motion preference still travels.
  weasel::UIStyle high_contrast = base;
  weasel::ApplyEndfieldAppearance(high_contrast, p, false, true);
  CHECK_EQ(high_contrast.endfield_theme, 0);
  CHECK(!high_contrast.endfield_contours);
  CHECK_EQ(high_contrast.endfield_motion, 1);
  CHECK_EQ(high_contrast.back_color, 0x11223344);
  CHECK_EQ(high_contrast.border, 5);

  // Classic skin with motion off.
  weasel::EndfieldAppearance classic;
  classic.theme = 0;
  classic.contours = true;
  classic.motion = 0;
  weasel::UIStyle plain = base;
  weasel::ApplyEndfieldAppearance(plain, classic, false, false);
  CHECK_EQ(plain.endfield_theme, 0);
  CHECK(!plain.endfield_contours);
  CHECK_EQ(plain.endfield_motion, 0);
  CHECK_EQ(plain.back_color, 0x11223344);

  // The inline preedit switch is authoritative in both directions: a base
  // style that enables it must be cleared when the preference is off, and a
  // fullscreen layout still keeps inline preedit unsupported when it is on.
  weasel::EndfieldAppearance inline_off;
  inline_off.inline_preedit = false;
  weasel::UIStyle enabled_base = base;
  enabled_base.inline_preedit = true;
  weasel::ApplyEndfieldAppearance(enabled_base, inline_off, false, false);
  CHECK(!enabled_base.inline_preedit);

  weasel::EndfieldAppearance inline_on;
  inline_on.inline_preedit = true;
  weasel::UIStyle disabled_base = base;
  disabled_base.inline_preedit = false;
  weasel::ApplyEndfieldAppearance(disabled_base, inline_on, false, false);
  CHECK(disabled_base.inline_preedit);

  weasel::EndfieldAppearance inline_on_fullscreen = inline_on;
  inline_on_fullscreen.layout = -1;
  weasel::UIStyle fullscreen_base = base;
  fullscreen_base.inline_preedit = true;
  fullscreen_base.layout_type = weasel::UIStyle::LAYOUT_HORIZONTAL_FULLSCREEN;
  weasel::ApplyEndfieldAppearance(fullscreen_base, inline_on_fullscreen, false,
                                  false);
  CHECK(!fullscreen_base.inline_preedit);

  // Light mode replaces the legacy neon marker with the readable amber, while
  // a custom color and the dark panel keep their own accent.
  weasel::EndfieldAppearance light_marker;
  light_marker.color_mode = 1;
  light_marker.text_only_highlight = true;
  light_marker.highlight_rgb = 0xfffa00;
  weasel::UIStyle light_marker_style = base;
  weasel::ApplyEndfieldAppearance(light_marker_style, light_marker, false,
                                  false);
  CHECK_EQ(light_marker_style.hilited_candidate_back_color,
           weasel::EndfieldAbgr(0xeead00));
  CHECK_EQ(light_marker_style.endfield_highlight_color,
           weasel::EndfieldAbgr(0xeead00));

  light_marker.highlight_rgb = 0x123456;
  weasel::UIStyle custom_marker_style = base;
  weasel::ApplyEndfieldAppearance(custom_marker_style, light_marker, false,
                                  false);
  CHECK_EQ(custom_marker_style.endfield_highlight_color,
           weasel::EndfieldAbgr(0x123456));

  weasel::EndfieldAppearance dark_marker;
  dark_marker.color_mode = 2;
  dark_marker.text_only_highlight = true;
  dark_marker.highlight_rgb = 0xfffa00;
  weasel::UIStyle dark_marker_style = base;
  weasel::ApplyEndfieldAppearance(dark_marker_style, dark_marker, false, false);
  CHECK_EQ(dark_marker_style.hilited_candidate_back_color,
           weasel::EndfieldAbgr(0xfffa00));
  CHECK_EQ(dark_marker_style.endfield_highlight_color,
           weasel::EndfieldAbgr(0xfffa00));

  // Each mode has its own selection accent, and the plate follows it too.
  weasel::EndfieldAppearance split_marker;
  split_marker.color_mode = 1;
  split_marker.text_only_highlight = true;
  split_marker.highlight_rgb = 0x123456;
  split_marker.highlight_rgb_dark = 0x654321;
  weasel::UIStyle split_light = base;
  weasel::ApplyEndfieldAppearance(split_light, split_marker, false, false);
  CHECK_EQ(split_light.hilited_candidate_back_color,
           weasel::EndfieldAbgr(0x123456));
  CHECK_EQ(split_light.endfield_highlight_color,
           weasel::EndfieldAbgr(0x123456));
  weasel::EndfieldAppearance split_marker_dark = split_marker;
  split_marker_dark.color_mode = 2;
  weasel::UIStyle split_dark = base;
  weasel::ApplyEndfieldAppearance(split_dark, split_marker_dark, true, false);
  CHECK_EQ(split_dark.hilited_candidate_back_color,
           weasel::EndfieldAbgr(0x654321));
  CHECK_EQ(split_dark.endfield_highlight_color,
           weasel::EndfieldAbgr(0x654321));

  // Defaults: amber on light panels, the skill's signal yellow on dark ones.
  weasel::EndfieldAppearance split_defaults;
  split_defaults.color_mode = 1;
  weasel::UIStyle defaults_light = base;
  weasel::ApplyEndfieldAppearance(defaults_light, split_defaults, false, false);
  CHECK_EQ(defaults_light.hilited_candidate_back_color,
           weasel::EndfieldAbgr(weasel::kEndfieldHighlightRgb));
  weasel::EndfieldAppearance split_defaults_dark = split_defaults;
  split_defaults_dark.color_mode = 2;
  weasel::UIStyle defaults_dark = base;
  weasel::ApplyEndfieldAppearance(defaults_dark, split_defaults_dark, true,
                                  false);
  CHECK_EQ(defaults_dark.hilited_candidate_back_color,
           weasel::EndfieldAbgr(weasel::kEndfieldHighlightDarkRgb));

  // Out-of-range saved value is clamped, never trusted blindly.
  weasel::EndfieldAppearance oversized = p;
  oversized.motion = 7;
  weasel::UIStyle clamped = base;
  weasel::ApplyEndfieldAppearance(clamped, oversized, false, false);
  CHECK_EQ(clamped.endfield_motion, 2);

  // A motion-only change is data-only: it must NOT rebuild the DirectWrite
  // resources guarded by the style diff. Refresh() still repaints and
  // relayouts unconditionally, so the new level is read on the next redraw
  // (motion-only change => redraw, no resource rebuild).
  weasel::UIStyle a, b;
  CHECK_EQ(a.endfield_motion, weasel::kEndfieldMotionDefault);
  a.endfield_motion = 0;
  b.endfield_motion = 2;
  CHECK(!(a != b));
  b.endfield_motion = 0;
  CHECK(!(a != b));
  a.endfield_theme = 1;
  CHECK(a.endfield_theme != b.endfield_theme);
  a.endfield_theme = 0;
  a.endfield_contours = true;
  CHECK(a.endfield_contours != b.endfield_contours);
}

// ---------------------------------------------------------------------------
// 4. UIStyle Boost archive layout must not change.
// ---------------------------------------------------------------------------
void TestBoostArchiveUnchanged() {
  std::cout << "-- boost archive layout --\n";
  weasel::UIStyle legacy;
  legacy.font_point = 14;
  legacy.inline_preedit = true;
  legacy.endfield_theme = 1;
  legacy.endfield_contours = true;
  legacy.endfield_motion = 0;

  weasel::UIStyle other = legacy;
  other.endfield_motion = 2;
  CHECK(SerializeStyle(legacy) == SerializeStyle(other));

  weasel::UIStyle target;
  target.endfield_motion = 1;
  target.endfield_theme = 1;
  const auto round_trip = DeserializeStyle(SerializeStyle(legacy), target);
  CHECK_EQ(round_trip.font_point, 14);
  CHECK(round_trip.inline_preedit);
  CHECK_EQ(round_trip.endfield_motion, 1);
  CHECK_EQ(round_trip.endfield_theme, 1);
}

// ---------------------------------------------------------------------------
// 5. IPC appearance action: additive keys, legacy order, old-client behavior.
// ---------------------------------------------------------------------------
void TestAppearanceWireBody() {
  std::cout << "-- appearance wire body --\n";
  weasel::UIStyle s;
  s.endfield_theme = 1;
  s.endfield_contours = true;
  s.endfield_motion = 2;
  CHECK(weasel::EndfieldAppearanceIPCBody(s) ==
        L"appearance.v1=2\nappearance.motion=2\n");

  s.endfield_motion = 1;
  CHECK(weasel::EndfieldAppearanceIPCBody(s) ==
        L"appearance.v1=2\nappearance.motion=1\n");

  // A classic palette still carries a non-default motion: v1=0 keeps old
  // clients classic while the additive motion key stays palette-independent.
  s.endfield_theme = 0;
  s.endfield_motion = 1;
  CHECK(weasel::EndfieldAppearanceIPCBody(s) ==
        L"appearance.v1=0\nappearance.motion=1\n");

  s.endfield_motion = 0;
  CHECK(weasel::EndfieldAppearanceIPCBody(s) ==
        L"appearance.v1=0\nappearance.motion=0\n");

  // Classic palette with the full default needs no appearance action at all.
  s.endfield_motion = 2;
  CHECK(weasel::EndfieldAppearanceIPCBody(s).empty());

  s.endfield_theme = 1;
  s.endfield_contours = false;
  s.endfield_motion = 1;
  CHECK(weasel::EndfieldAppearanceIPCBody(s) ==
        L"appearance.v1=1\nappearance.motion=1\n");

  s.endfield_motion = 99;
  const auto clamped = weasel::EndfieldAppearanceIPCBody(s);
  CHECK(clamped == L"appearance.v1=1\nappearance.motion=2\n");
  CHECK(clamped.find(L"appearance.v1=") <
        clamped.find(L"appearance.motion="));
}

void TestStylerParsesAppearance() {
  std::cout << "-- styler parses appearance --\n";
  weasel::UIStyle style;
  style.font_point = 14;
  style.inline_preedit = true;
  style.endfield_motion = 0;  // must not travel through the style archive
  const auto archive = SerializeStyle(style);

  // New server -> new client: style first, then the additive motion key.
  {
    std::wstring commit;
    weasel::UIStyle target;
    target.font_point = 0;
    weasel::ResponseParser parser(&commit, nullptr, nullptr, nullptr, &target);
    parser.Feed(L"action=style,appearance");
    FeedStyle(parser, archive);
    parser.Feed(L"appearance.v1=2");
    parser.Feed(L"appearance.motion=1");
    CHECK_EQ(target.endfield_theme, 1);
    CHECK(target.endfield_contours);
    CHECK_EQ(target.endfield_motion, 1);
    CHECK_EQ(target.font_point, 14);
    CHECK(target.inline_preedit);
  }

  // Old server (or old client payload): appearance.v1 only.
  {
    std::wstring commit;
    weasel::UIStyle target;
    weasel::ResponseParser parser(&commit, nullptr, nullptr, nullptr, &target);
    parser.Feed(L"action=style,appearance");
    FeedStyle(parser, archive);
    parser.Feed(L"appearance.v1=1");
    CHECK_EQ(target.endfield_theme, 1);
    CHECK(!target.endfield_contours);
    CHECK_EQ(target.endfield_motion, 2);
  }

  // Independent appearance action: motion alone, no style archive in flight.
  {
    std::wstring commit;
    weasel::UIStyle target;
    weasel::ResponseParser parser(&commit, nullptr, nullptr, nullptr, &target);
    parser.Feed(L"action=appearance");
    parser.Feed(L"appearance.motion=0");
    CHECK_EQ(target.endfield_theme, 0);
    CHECK_EQ(target.endfield_motion, 0);
  }

  // A later plain style archive clears the overlay; nothing leaks across
  // responses, so toggling the skin back to classic is immediate.
  {
    std::wstring commit;
    weasel::UIStyle target;
    weasel::ResponseParser parser(&commit, nullptr, nullptr, nullptr, &target);
    parser.Feed(L"action=style,appearance");
    FeedStyle(parser, archive);
    parser.Feed(L"appearance.v1=2");
    parser.Feed(L"appearance.motion=0");
    CHECK_EQ(target.endfield_motion, 0);
    parser.Feed(L"action=style");
    FeedStyle(parser, archive);
    CHECK_EQ(target.endfield_theme, 0);
    CHECK(!target.endfield_contours);
    CHECK_EQ(target.endfield_motion, 2);
  }

  // Invalid or unknown appearance keys are ignored, never crash.
  {
    std::wstring commit;
    weasel::UIStyle target;
    target.endfield_motion = 1;
    weasel::ResponseParser parser(&commit, nullptr, nullptr, nullptr, &target);
    parser.Feed(L"action=appearance");
    parser.Feed(L"appearance.motion=3");
    parser.Feed(L"appearance.motion=-1");
    parser.Feed(L"appearance.v1=7");
    parser.Feed(L"appearance.unknown=42");
    CHECK_EQ(target.endfield_motion, 1);
    CHECK_EQ(target.endfield_theme, 0);
    CHECK(!target.endfield_contours);
  }
}

void TestLegacyClientStaysCompatible() {
  std::cout << "-- legacy client compatibility --\n";
  weasel::UIStyle style;
  style.font_point = 14;
  style.inline_preedit = true;
  const auto archive = SerializeStyle(style);

  // Old client (pre-motion Styler) receives the new server payload. The v1
  // meaning is unchanged and the additive motion line is ignored, so the
  // client keeps the full default it was built with.
  weasel::UIStyle legacy;
  LegacyStylerStore(legacy, {L"style"}, archive);
  LegacyStylerStore(legacy, {L"appearance", L"v1"}, L"1");
  LegacyStylerStore(legacy, {L"appearance", L"motion"},
                    L"0");  // unknown to the old Styler
  CHECK_EQ(legacy.endfield_theme, 1);
  CHECK(!legacy.endfield_contours);
  CHECK_EQ(legacy.endfield_motion, weasel::kEndfieldMotionDefault);
  CHECK_EQ(legacy.font_point, 14);
  CHECK(legacy.inline_preedit);

  // The historical appearance.v1=2 payload still means Endfield + contours.
  LegacyStylerStore(legacy, {L"appearance", L"v1"}, L"2");
  CHECK_EQ(legacy.endfield_theme, 1);
  CHECK(legacy.endfield_contours);
}

}  // namespace

int main() {
  std::cout << "TestEndfieldMotion\n";
  TestAppearanceFileDefaults();
  TestAppearanceFileMotion();
  TestAppearanceWriterRoundTrip();
  TestMotionGates();
  TestApplyAppearance();
  TestBoostArchiveUnchanged();
  TestAppearanceWireBody();
  TestStylerParsesAppearance();
  TestLegacyClientStaysCompatible();

  std::cout << "\n" << (g_total - g_failed) << "/" << g_total
            << " checks passed, " << g_failed << " failed.\n";
  return g_failed == 0 ? 0 : 1;
}
