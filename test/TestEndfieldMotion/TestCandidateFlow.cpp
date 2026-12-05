// TestCandidateFlow.cpp : native Windows harness for the real candidate panel.
// Drives the product weasel::UI / WeaselPanel (same sources as the TSF path)
// and checks entry reveal lifecycle, style hand-off, owner-window reentry and
// the inline/no-preedit layouts with actual rendered pixels.
//
// Build/run with run-candidate-flow-tests.ps1. Exit code is the failure count.

#include <windows.h>

#include <EndfieldAppearance.h>
#include <WeaselUI.h>
#include <WeaselPanel.h>
#include <EndfieldMotion.h>
#include <d2d.h>
#include <atlimage.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace weasel;

// No imported fonts are selected by this isolated candidate-flow fixture.
fs::path WeaselUserDataPath() { return {}; }

namespace {

int g_total = 0;
int g_failed = 0;
fs::path g_out_dir;

WNDPROC g_panel_proc = nullptr;
unsigned g_paint_messages = 0;

LRESULT CALLBACK CountPaintProc(HWND hwnd, UINT msg, WPARAM wParam,
                                LPARAM lParam) {
  if (msg == WM_PAINT)
    ++g_paint_messages;
  return CallWindowProcW(g_panel_proc, hwnd, msg, wParam, lParam);
}

void CheckImpl(bool ok, const char* expr, int line) {
  ++g_total;
  if (ok) {
    std::printf("[PASS] %s  (line %d)\n", expr, line);
  } else {
    ++g_failed;
    std::printf("[FAIL] %s  (line %d)\n", expr, line);
  }
}
void CheckEqImpl(long long actual, long long expected, const char* expr,
                 int line) {
  ++g_total;
  if (actual == expected) {
    std::printf("[PASS] %s == %lld  (line %d)\n", expr, expected, line);
  } else {
    ++g_failed;
    std::printf("[FAIL] %s expected %lld but got %lld  (line %d)\n", expr,
                expected, actual, line);
  }
}
#define CHECK(expr) CheckImpl((expr), #expr, __LINE__)
#define CHECK_EQ(actual, expected) \
  CheckEqImpl((actual), (expected), #actual, __LINE__)

HINSTANCE g_instance = nullptr;
constexpr wchar_t kHostClass[] = L"EFCandidateFlowHost";

HWND CreateHost(const wchar_t* title) {
  return CreateWindowExW(0, kHostClass, title, WS_OVERLAPPEDWINDOW,
                         CW_USEDEFAULT, CW_USEDEFAULT, 420, 300, nullptr,
                         nullptr, g_instance, nullptr);
}

void PumpFor(int milliseconds) {
  const ULONGLONG end = GetTickCount64() + ULONGLONG(milliseconds);
  MSG msg;
  for (;;) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT)
        return;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (GetTickCount64() >= end)
      return;
    ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 1, QS_ALLINPUT);
  }
}

WeaselPanel* PanelOf(UI& ui) {
  HWND hwnd = ui.hwnd();
  if (!hwnd)
    return nullptr;
  return reinterpret_cast<WeaselPanel*>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

void FillBaseStyle(UIStyle& s, bool inline_preedit, bool contours, int motion,
                   bool dark) {
  s.font_face = L"Microsoft YaHei";
  s.label_font_face = L"Microsoft YaHei";
  s.comment_font_face = L"Microsoft YaHei";
  s.font_point = 14;
  s.label_font_point = 14;
  s.comment_font_point = 14;
  s.candidate_abbreviate_length = 0;
  s.layout_type = UIStyle::LAYOUT_VERTICAL;
  s.align_type = UIStyle::ALIGN_CENTER;
  s.min_width = 220;
  s.max_width = 0;
  s.min_height = 0;
  s.max_height = 0;
  s.border = 3;
  s.margin_x = 12;
  s.margin_y = 12;
  s.spacing = 10;
  s.candidate_spacing = 5;
  s.hilite_spacing = 4;
  s.hilite_padding_x = 2;
  s.hilite_padding_y = 2;
  s.round_corner = 4;
  s.round_corner_ex = 4;
  s.shadow_radius = 0;
  s.shadow_offset_x = 0;
  s.shadow_offset_y = 0;
  s.label_text_format = L"%s.";
  s.hover_type = UIStyle::NONE;
  s.preedit_type = UIStyle::COMPOSITION;
  s.inline_preedit = inline_preedit;
  s.client_caps = inline_preedit ? INLINE_PREEDIT_CAPABLE : 0;
  EndfieldAppearance p;
  p.theme = 1;
  p.inline_preedit = inline_preedit;
  p.text_only_highlight = false;
  p.color_mode = dark ? 2 : 1;
  p.font_point = 14;
  p.layout = UIStyle::LAYOUT_VERTICAL;
  p.contours = contours;
  p.motion = motion;
  ApplyEndfieldAppearance(s, p, dark);
  s.endfield_motion = motion;
}

Context MakeContext(bool with_preedit, bool with_candidates = true,
                   const wchar_t* first = L"终末地") {
  Context c;
  if (with_preedit) {
    c.preedit = Text(L"zhong");
    c.preedit.attributes.emplace_back(0, 5, HIGHLIGHTED);
  }
  if (!with_candidates)
    return c;
  c.cinfo.currentPage = 0;
  c.cinfo.totalPages = 1;
  c.cinfo.highlighted = 0;
  c.cinfo.is_last_page = true;
  c.cinfo.labels = {Text(L"1"), Text(L"2"), Text(L"3"), Text(L"4")};
  c.cinfo.candies = {Text(first), Text(L"终末"), Text(L"终端"), Text(L"终结")};
  c.cinfo.comments = {Text(L"zhōng mò dì"), Text(L"zhōng mò"),
                      Text(L"zhōng duān"), Text(L"zhōng jié")};
  return c;
}

Status MakeStatus() {
  Status s;
  s.composing = true;
  s.schema_name = L"终末地";
  s.schema_id = L"endfield_candidate_flow";
  return s;
}

struct Image {
  int width = 0;
  int height = 0;
  std::vector<unsigned char> bgra;
};

Image Capture(UI& ui, const wchar_t* png_name = nullptr) {
  Image out;
  HWND hwnd = ui.hwnd();
  if (!hwnd)
    return out;
  RECT rect{};
  if (!GetClientRect(hwnd, &rect) || rect.right <= 0 || rect.bottom <= 0)
    return out;
  CImage image;
  image.Create(rect.right, rect.bottom, 32);
  HDC dc = image.GetDC();
  SendMessageW(hwnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
  image.ReleaseDC();
  out.width = rect.right;
  out.height = rect.bottom;
  const int pitch = image.GetPitch();
  const auto* bits = static_cast<const unsigned char*>(image.GetBits());
  out.bgra.resize(size_t(out.width) * out.height * 4);
  for (int y = 0; y < out.height; ++y)
    std::memcpy(&out.bgra[size_t(y) * out.width * 4], bits + size_t(y) * pitch,
                size_t(out.width) * 4);
  if (png_name && !g_out_dir.empty()) {
    std::error_code ec;
    fs::create_directories(g_out_dir, ec);
    image.Save((g_out_dir / png_name).c_str(), Gdiplus::ImageFormatPNG);
  }
  return out;
}

struct DiffStats {
  long long total = 0;
  long long quadrants[4] = {0, 0, 0, 0};  // row-half * 2 + column-half
};

DiffStats Diff(const Image& a, const Image& b) {
  DiffStats stats;
  if (a.width != b.width || a.height != b.height)
    return stats;
  for (int y = 0; y < a.height; ++y) {
    for (int x = 0; x < a.width; ++x) {
      const size_t offset = (size_t(y) * a.width + x) * 4;
      if (std::memcmp(&a.bgra[offset], &b.bgra[offset], 4) == 0)
        continue;
      ++stats.total;
      const int quadrant = (y < a.height / 2 ? 0 : 2) +
                           (x < a.width / 2 ? 0 : 1);
      ++stats.quadrants[quadrant];
    }
  }
  return stats;
}

bool ImagesEqual(const Image& a, const Image& b) {
  return a.width == b.width && a.height == b.height && a.bgra == b.bgra;
}

bool AllBlack(const Image& image) {
  if (image.bgra.empty())
    return false;
  for (size_t i = 0; i < image.bgra.size(); i += 4) {
    if (image.bgra[i] || image.bgra[i + 1] || image.bgra[i + 2])
      return false;
  }
  return true;
}

bool ContoursDifferInOppositeCorners(const DiffStats& diff) {
  // CImage rows may be bottom-up; accept either diagonal.
  const bool diagonal_a = diff.quadrants[1] > 0 && diff.quadrants[2] > 0;
  const bool diagonal_b = diff.quadrants[0] > 0 && diff.quadrants[3] > 0;
  return (diagonal_a || diagonal_b) && diff.total > 8;
}

struct Scenario {
  bool inline_preedit = false;
  bool contours = true;
  bool with_preedit = true;
  bool dark = true;
  int motion = 0;
  bool with_candidates = true;
  bool text_only = false;
};

bool RenderScenario(HWND owner, const Scenario& scenario, Image* captured,
                    const wchar_t* png_name) {
  UI ui;
  UIStyle style;
  FillBaseStyle(style, scenario.inline_preedit, scenario.contours,
                scenario.motion, scenario.dark);
  if (scenario.text_only) {
    style.endfield_text_only_highlight = true;
    style.endfield_highlight_color = EndfieldAbgr(0x26d8a4);
  }
  if (!scenario.contours) {
    // Layout reserves a 16*dpi gutter only when contours are enabled. Match
    // that reservation so the contour-on/off captures share dimensions and
    // the pixel diff isolates the contour ink rather than layout shift.
    style.margin_x = 16;
    style.margin_y = 16;
  }
  Context context =
      MakeContext(scenario.with_preedit, scenario.with_candidates);
  const Status status = MakeStatus();
  if (!ui.Create(owner))
    return false;
  ui.style() = style;
  ui.Update(context, status);
  RECT anchor{320, 220, 540, 250};
  ui.UpdateInputPosition(anchor);
  ui.Refresh();
  ui.Show();
  PumpFor(120);
  if (!ui.hwnd())
    return false;
  if (captured)
    *captured = Capture(ui, png_name);
  ui.Destroy(true);
  return true;
}

// ---------------------------------------------------------------------------
// 1. Entry reveal survives position/layout/theme refresh, ends on content
//    change, and re-arms after hide/show.
// ---------------------------------------------------------------------------
void TestRevealLifecycle() {
  std::printf("-- reveal lifecycle --\n");
  HWND owner = CreateHost(L"reveal-owner");
  if (!owner) {
    CHECK(!"host window");
    return;
  }
  UI ui;
  UIStyle style;
  FillBaseStyle(style, /*inline_preedit=*/false, /*contours=*/true,
                /*motion=*/2, /*dark=*/true);
  Context context = MakeContext(true);
  const Status status = MakeStatus();
  CHECK(ui.Create(owner));
  ui.style() = style;
  ui.Update(context, status);
  RECT anchor{320, 220, 540, 250};
  ui.UpdateInputPosition(anchor);
  ui.Refresh();
  ui.Show();
  PumpFor(35);
  WeaselPanel* panel = PanelOf(ui);
  CHECK(panel != nullptr);
  if (!panel) {
    DestroyWindow(owner);
    return;
  }
  CHECK(panel->IsRevealShown());
  CHECK(panel->IsRevealActive());
  CHECK(panel->RevealDuration() > 0);

  // Position-only refreshes (the same MoveTo/Refresh pair a second monitor or
  // a host that moves its caret repeatedly produces) must not cut the wipe.
  for (int i = 0; i < 3; ++i) {
    RECT moved = anchor;
    moved.left += i + 1;
    moved.right += i + 1;
    ui.UpdateInputPosition(moved);
    ui.Refresh();
    PumpFor(4);
  }
  CHECK(panel->IsRevealActive());

  // Identical repeated updates are not content changes.
  ui.Update(context, status);
  PumpFor(2);
  CHECK(panel->IsRevealActive());

  // Theme broadcasts with the same content keep the reveal.
  SendMessageW(ui.hwnd(), WM_SETTINGCHANGE, 0, 0);
  PumpFor(2);
  CHECK(panel->IsRevealActive());
  SendMessageW(ui.hwnd(), WM_THEMECHANGED, 0, 0);
  PumpFor(2);
  CHECK(panel->IsRevealActive());

  // Status-only changes (ascii mode / full shape) are not new text: the
  // reveal keeps playing for the already visible candidates.
  Status ascii = status;
  ascii.ascii_mode = true;
  ui.Update(context, ascii);
  PumpFor(2);
  CHECK(panel->IsRevealActive());
  ui.Update(context, status);
  PumpFor(2);
  CHECK(panel->IsRevealActive());

  // Style-only hand-off (what CCandidateList does for a theme response):
  // new palette/motion, same content.
  UIStyle light = style;
  {
    EndfieldAppearance p;
    p.theme = 1;
    p.inline_preedit = style.inline_preedit;
    p.text_only_highlight = style.endfield_text_only_highlight;
    p.color_mode = 1;
    p.font_point = 14;
    p.layout = UIStyle::LAYOUT_VERTICAL;
    p.contours = true;
    p.motion = 2;
    ApplyEndfieldAppearance(light, p, false);
    light.endfield_motion = 2;
  }
  ui.style() = light;
  ui.Refresh();
  PumpFor(2);
  CHECK(panel->IsRevealActive());

  // Typing/paging changes semantic content: the wipe must end immediately.
  context.cinfo.highlighted = 1;
  context.cinfo.candies[0].str = L"不同";
  ui.Update(context, status);
  PumpFor(2);
  CHECK(!panel->IsRevealActive());

  // A theme change after the reveal completed must not replay it.
  ui.Refresh();
  SendMessageW(ui.hwnd(), WM_THEMECHANGED, 0, 0);
  PumpFor(2);
  CHECK(!panel->IsRevealActive());

  // Reentry (hide/show) re-arms the reveal with the current style.
  ui.Hide();
  ui.Show();
  PumpFor(35);
  CHECK(panel->IsRevealActive());

  // Reduced motion: closing the gate while a reveal is in flight finishes it
  // immediately on the settings broadcast instead of playing the rest.
  ui.style().endfield_motion = 0;
  SendMessageW(ui.hwnd(), WM_SETTINGCHANGE, 0, 0);
  PumpFor(2);
  CHECK(!panel->IsRevealActive());
  CHECK_EQ(EndfieldRevealDurationMs(ui.style()), 0);

  ui.Destroy(true);
  DestroyWindow(owner);
  PumpFor(10);
}

// ---------------------------------------------------------------------------
// 2. The overlay is not part of UIStyle::operator!=; the panel hand-off still
//    has to see it.
// ---------------------------------------------------------------------------
void TestOverlayStyleDiff() {
  std::printf("-- overlay style diff --\n");
  UIStyle base;
  base.endfield_theme = 1;
  base.endfield_contours = true;
  base.endfield_motion = 2;
  UIStyle other = base;
  other.endfield_motion = 0;
  CHECK(!(base != other));             // legacy archive/diff behavior
  CHECK(PanelStyleDiffers(base, other));  // panel does see motion

  other = base;
  other.endfield_contours = false;
  CHECK(!(base != other));
  CHECK(PanelStyleDiffers(base, other));

  other = base;
  other.endfield_theme = 0;
  CHECK(PanelStyleDiffers(base, other));

  other = base;
  other.font_point = 20;
  CHECK(base != other);
  CHECK(PanelStyleDiffers(base, other));

  // The TSF _ApplyStyle hand-off: copies only on a render-visible change and
  // normalizes the client capability bit first so a lagging archive value
  // does not force a copy on every key.
  UIStyle live;
  live.inline_preedit = true;
  live.client_caps = INLINE_PREEDIT_CAPABLE;
  UIStyle shadow = live;
  shadow.client_caps = 0;  // stale server archive
  CHECK(!ApplyPanelStyle(live, shadow));
  CHECK_EQ(shadow.client_caps, INLINE_PREEDIT_CAPABLE);

  shadow.endfield_motion = 0;
  CHECK(ApplyPanelStyle(live, shadow));
  CHECK_EQ(live.endfield_motion, 0);
  shadow.endfield_motion = 1;
  CHECK(ApplyPanelStyle(live, shadow));
  CHECK_EQ(live.endfield_motion, 1);
  CHECK(!ApplyPanelStyle(live, shadow));

  shadow.endfield_contours = !live.endfield_contours;
  CHECK(ApplyPanelStyle(live, shadow));
  CHECK_EQ(live.endfield_contours, shadow.endfield_contours);
}

// ---------------------------------------------------------------------------
// 3. Real pixels: normal layout draws the preedit and the contours; inline
//    preedit removes the preedit column/row and draws nothing for it, and the
//    contours still render in that layout.
// ---------------------------------------------------------------------------
void TestContourAndInlineLayoutPixels() {
  std::printf("-- contour / inline preedit pixels --\n");
  HWND owner = CreateHost(L"pixel-owner");
  if (!owner) {
    CHECK(!"host window");
    return;
  }
  Image normal_contour, normal_plain, inline_contour, inline_plain,
      inline_no_preedit, inline_no_candidates;

  CHECK(RenderScenario(owner, {false, true, true, true, 0}, &normal_contour,
                       L"candidate-normal-contour.png"));
  CHECK(RenderScenario(owner, {false, false, true, true, 0}, &normal_plain,
                       L"candidate-normal-plain.png"));
  CHECK(RenderScenario(owner, {true, true, true, true, 0}, &inline_contour,
                       L"candidate-inline-contour.png"));
  CHECK(RenderScenario(owner, {true, false, true, true, 0}, &inline_plain,
                       L"candidate-inline-plain.png"));
  CHECK(RenderScenario(owner, {true, true, false, true, 0},
                       &inline_no_preedit,
                       L"candidate-inline-no-preedit.png"));
  CHECK(RenderScenario(owner, {true, true, true, true, 0, false},
                       &inline_no_candidates,
                       L"candidate-inline-no-candidates.png"));

  CHECK(normal_contour.width > 0 && normal_contour.height > 0);
  CHECK(inline_contour.width > 0 && inline_contour.height > 0);

  // A panel-side preedit row exists only outside inline mode.
  CHECK(inline_contour.height < normal_contour.height);

  // Inline preedit is not painted into the candidate panel: the panel is pixel
  // identical whether the context carries the preedit string or not.
  CHECK(ImagesEqual(inline_contour, inline_no_preedit));

  // Contours are real rendered ink in both layouts.
  const DiffStats normal_diff = Diff(normal_contour, normal_plain);
  CHECK(ContoursDifferInOppositeCorners(normal_diff));
  const DiffStats inline_diff = Diff(inline_contour, inline_plain);
  CHECK(ContoursDifferInOppositeCorners(inline_diff));

  Image text_only;
  CHECK(RenderScenario(owner, {false, true, true, true, 0, true, true},
                       &text_only, L"candidate-text-highlight.png"));
  const auto count_color = [](const Image& image, unsigned rgb) {
    size_t matches = 0;
    for (size_t i = 0; i < image.bgra.size(); i += 4) {
      const unsigned pixel = (unsigned(image.bgra[i + 2]) << 16) |
                             (unsigned(image.bgra[i + 1]) << 8) |
                             unsigned(image.bgra[i]);
      if (pixel == rgb) ++matches;
    }
    return matches;
  };
  CHECK(count_color(normal_contour, 0xfffa00) > 100);
  CHECK_EQ(count_color(text_only, 0xfffa00), 0);
  CHECK(count_color(text_only, 0x26d8a4) > 0);

  // Inline preedit with no candidates paints nothing at all.
  CHECK(AllBlack(inline_no_candidates));

  std::printf("   normal %dx%d, inline %dx%d, contour diff normal=%lld "
              "inline(preedit rows)=%lld\n",
              normal_contour.width, normal_contour.height,
              inline_contour.width, inline_contour.height, normal_diff.total,
              inline_diff.total);

  DestroyWindow(owner);
  PumpFor(10);
}

// ---------------------------------------------------------------------------
// 4. Owner window destroyed underneath the popup: the panel must clear the
//    stale handle, recreate on the next owner, and reveal again.
// ---------------------------------------------------------------------------
void TestOwnerDestroyRecreate() {
  std::printf("-- owner destroy / recreate --\n");
  HWND owner = CreateHost(L"owner-one");
  if (!owner) {
    CHECK(!"host window");
    return;
  }
  UI ui;
  UIStyle style;
  FillBaseStyle(style, false, true, 2, true);
  Context context = MakeContext(true);
  const Status status = MakeStatus();
  CHECK(ui.Create(owner));
  ui.style() = style;
  ui.Update(context, status);
  RECT anchor{320, 220, 540, 250};
  ui.UpdateInputPosition(anchor);
  ui.Refresh();
  ui.Show();
  PumpFor(35);
  WeaselPanel* panel = PanelOf(ui);
  CHECK(panel != nullptr);
  if (!panel) {
    DestroyWindow(owner);
    return;
  }
  CHECK(panel->IsRevealActive());
  CHECK(panel->IsWindow());

  // The owner takes the owned popup with it.
  DestroyWindow(owner);
  PumpFor(30);
  CHECK(ui.hwnd() == nullptr);

  HWND owner2 = CreateHost(L"owner-two");
  CHECK(owner2 != nullptr);
  CHECK(ui.Create(owner2));
  CHECK(ui.hwnd() != nullptr);
  ui.UpdateInputPosition(anchor);
  ui.Refresh();
  ui.Show();
  PumpFor(35);
  WeaselPanel* recreated = PanelOf(ui);
  CHECK(recreated != nullptr);
  CHECK(recreated && recreated->IsWindow());
  CHECK(recreated && recreated->IsRevealShown());
  CHECK(recreated && recreated->IsRevealActive());

  // Repeated create on a live popup stays idempotent and keeps the window.
  HWND live = ui.hwnd();
  CHECK(ui.Create(owner2));
  CHECK(ui.hwnd() == live);

  ui.Destroy(true);
  DestroyWindow(owner2);
  PumpFor(10);
}

// ---------------------------------------------------------------------------
// 5. Style-only hand-off: Update() early-returns for unchanged content, so the
//    explicit Refresh is what makes a light/dark response visible.
// ---------------------------------------------------------------------------
void TestStyleOnlyRepaint() {
  std::printf("-- style-only repaint --\n");
  HWND owner = CreateHost(L"style-owner");
  if (!owner) {
    CHECK(!"host window");
    return;
  }
  UI ui;
  UIStyle dark;
  FillBaseStyle(dark, false, true, 0, true);
  Context context = MakeContext(true);
  const Status status = MakeStatus();
  CHECK(ui.Create(owner));
  ui.style() = dark;
  ui.Update(context, status);
  RECT anchor{320, 220, 540, 250};
  ui.UpdateInputPosition(anchor);
  ui.Refresh();
  ui.Show();
  PumpFor(200);
  const Image before = Capture(ui, L"style-before-dark.png");
  CHECK(before.width > 0);
  WeaselPanel* panel = PanelOf(ui);
  CHECK(panel != nullptr);
  g_panel_proc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
      ui.hwnd(), GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(CountPaintProc)));
  g_paint_messages = 0;

  UIStyle light = dark;
  {
    EndfieldAppearance p;
    p.theme = 1;
    p.inline_preedit = dark.inline_preedit;
    p.text_only_highlight = dark.endfield_text_only_highlight;
    p.color_mode = 1;
    p.font_point = 14;
    p.layout = UIStyle::LAYOUT_VERTICAL;
    p.contours = true;
    p.motion = 0;
    ApplyEndfieldAppearance(light, p, false);
    light.endfield_motion = 0;
  }
  CHECK(PanelStyleDiffers(ui.style(), light));
  ui.style() = light;
  // Same context/status: UI::Update deliberately early-returns and does not
  // invalidate the window, so no WM_PAINT reaches the panel.
  ui.Update(context, status);
  PumpFor(20);
  CHECK_EQ(g_paint_messages, 0);

  // The TSF hand-off calls Refresh for a same-content style change.
  ui.Refresh();
  PumpFor(30);
  CHECK(g_paint_messages > 0);
  SetWindowLongPtrW(ui.hwnd(), GWLP_WNDPROC,
                    reinterpret_cast<LONG_PTR>(g_panel_proc));
  g_panel_proc = nullptr;

  const Image repainted = Capture(ui, L"style-after-refresh.png");
  CHECK(!ImagesEqual(before, repainted));
  const DiffStats diff = Diff(before, repainted);
  CHECK(diff.total > (long long)before.width * before.height / 10);
  CHECK(panel && !panel->IsRevealActive());

  std::printf("   dark->light changed %lld pixels\n", diff.total);
  ui.Destroy(true);
  DestroyWindow(owner);
  PumpFor(10);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  for (int i = 1; i < argc; ++i) {
    const std::wstring arg = argv[i];
    if (arg.rfind(L"--out=", 0) == 0)
      g_out_dir = arg.substr(6);
  }

  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const HRESULT devices = DeviceResources::Get().EnsureInitialized();
  if (FAILED(com) || FAILED(devices)) {
    std::printf("device/COM initialization failed\n");
    return 100;
  }
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  SetWeaselLogLevel(1);
  g_instance = GetModuleHandleW(nullptr);

  WNDCLASSW wc = {};
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = g_instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kHostClass;
  if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
    std::printf("host class registration failed\n");
    return 101;
  }

  std::printf("TestCandidateFlow\n");
  TestOverlayStyleDiff();
  TestRevealLifecycle();
  TestStyleOnlyRepaint();
  TestContourAndInlineLayoutPixels();
  TestOwnerDestroyRecreate();

  std::printf("\n%d/%d checks passed, %d failed.\n", g_total - g_failed,
              g_total, g_failed);
  return g_failed;
}