// TestFullscreenFocus.cpp : native regression harness for the candidate panel's
// activation behaviour over a borderless full-screen host.
//
// The scenarios create the product weasel::UI / WeaselPanel, not a mock. They
// assert that the host keeps the active window and (when the desktop has a
// foreground window) the system foreground across Create, show, reposition,
// refresh, mouse activation messages and hide. They also cover the owned-popup
// reparent path, the hidden-owner status window path, the embedded settings
// preview and the full-screen layout.
//
// Build/run with run-focus-tests.ps1. Exit code is the number of failed checks
// (or 100+ for setup failures).

#include <windows.h>

#include <EndfieldAppearance.h>
#include <WeaselPanel.h>
#include <WeaselUI.h>
#include <d2d.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using namespace weasel;

// The isolated harness never selects an imported candidate font.
fs::path WeaselUserDataPath() { return {}; }

namespace {

int g_total = 0;
int g_failed = 0;
HINSTANCE g_instance = nullptr;
HWND g_host = nullptr;
HWND g_panel = nullptr;
bool g_foreground_available = false;
bool g_private_desktop = false;
int g_activate_events = 0;
int g_focus_events = 0;
int g_panel_activation_requests = 0;

constexpr wchar_t kHostClass[] = L"EFullscreenFocusHost";

void Pump(int milliseconds) {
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
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 1, QS_ALLINPUT);
  }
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
#define CHECK(expr) CheckImpl((expr), #expr, __LINE__)

LRESULT CALLBACK HostProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (msg == WM_CLOSE) {
    DestroyWindow(hwnd);
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK CbtProc(int code, WPARAM wParam, LPARAM lParam) {
  const HWND target = (HWND)wParam;
  if (code == HCBT_ACTIVATE) {
    ++g_activate_events;
    if (target && target == g_panel)
      ++g_panel_activation_requests;
  } else if (code == HCBT_SETFOCUS) {
    ++g_focus_events;
    if (target && target == g_panel)
      ++g_panel_activation_requests;
  }
  return CallNextHookEx(nullptr, code, wParam, lParam);
}

bool OwnActiveWindow() {
  return GetActiveWindow() == g_host && GetFocus() == g_host;
}

bool OwnForegroundWindow() {
  HWND foreground = GetForegroundWindow();
  if (!foreground)
    return true;  // isolated desktop: the active window is the whole contract
  return foreground == g_host;
}

void CheckHostStaysActive(const char* what) {
  CHECK(OwnActiveWindow() && OwnForegroundWindow());
  if (!OwnActiveWindow() || !OwnForegroundWindow()) {
    std::printf("       host=%p active=%p focus=%p foreground=%p\n",
                (void*)g_host, (void*)GetActiveWindow(), (void*)GetFocus(),
                (void*)GetForegroundWindow());
  }
}

LONG_PTR PanelExStyle() {
  return g_panel ? GetWindowLongPtrW(g_panel, GWL_EXSTYLE) : 0;
}

void CheckPanelNoActivate(const char* what) {
  CHECK(g_panel != nullptr);
  CHECK((PanelExStyle() & WS_EX_NOACTIVATE) != 0);
  if (what && *what)
    std::printf("       %s: exstyle=0x%llx owner=%p topmost=%d noactivate=%d\n",
                what, (unsigned long long)PanelExStyle(),
                (void*)(g_panel ? GetWindow(g_panel, GW_OWNER) : nullptr),
                (int)((PanelExStyle() & WS_EX_TOPMOST) != 0),
                (int)((PanelExStyle() & WS_EX_NOACTIVATE) != 0));
}

void FillBaseStyle(UIStyle& style) {
  style.font_face = L"Microsoft YaHei";
  style.label_font_face = L"Microsoft YaHei";
  style.comment_font_face = L"Microsoft YaHei";
  style.font_point = 14;
  style.label_font_point = 14;
  style.comment_font_point = 14;
  style.candidate_abbreviate_length = 0;
  style.layout_type = UIStyle::LAYOUT_VERTICAL;
  style.align_type = UIStyle::ALIGN_CENTER;
  style.min_width = 220;
  style.max_width = 0;
  style.min_height = 0;
  style.max_height = 0;
  style.border = 3;
  style.margin_x = 12;
  style.margin_y = 12;
  style.spacing = 10;
  style.candidate_spacing = 5;
  style.hilite_spacing = 4;
  style.hilite_padding_x = 2;
  style.hilite_padding_y = 2;
  style.round_corner = 4;
  style.round_corner_ex = 4;
  style.shadow_radius = 0;
  style.shadow_offset_x = 0;
  style.shadow_offset_y = 0;
  style.label_text_format = L"%s.";
  style.inline_preedit = false;
  style.hover_type = UIStyle::NONE;
  style.preedit_type = UIStyle::COMPOSITION;
  style.client_caps = INLINE_PREEDIT_CAPABLE;
  EndfieldAppearance appearance;
  appearance.theme = 1;
  appearance.color_mode = 2;
  appearance.font_point = 14;
  appearance.layout = UIStyle::LAYOUT_VERTICAL;
  appearance.contours = true;
  appearance.motion = 0;
  ApplyEndfieldAppearance(style, appearance, true);
  style.endfield_motion = 0;
}

Context MakeContext() {
  Context context;
  context.preedit = Text(L"zhong");
  context.preedit.attributes.emplace_back(0, 5, HIGHLIGHTED);
  context.cinfo.currentPage = 0;
  context.cinfo.totalPages = 1;
  context.cinfo.highlighted = 0;
  context.cinfo.is_last_page = true;
  context.cinfo.labels = {Text(L"1"), Text(L"2"), Text(L"3"), Text(L"4")};
  context.cinfo.candies = {Text(L"\u7ec8\u672b\u5730"), Text(L"\u7ec8\u672b"),
                           Text(L"\u7ec8\u7aef"), Text(L"\u7ec8\u7ed3")};
  context.cinfo.comments = {Text(L"zhong mo di"), Text(L"zhong mo"),
                            Text(L"zhong duan"), Text(L"zhong jie")};
  return context;
}

Status MakeStatus() {
  Status status;
  status.composing = true;
  status.schema_name = L"Endfield";
  status.schema_id = L"fullscreen_focus_test";
  return status;
}

// Give the harness a real active window. On a normal desktop the foreground
// window can be taken with AttachThreadInput; a private desktop has no system
// foreground, so the per-thread active window is the observable contract.
bool EstablishHost() {
  HWND previous = GetForegroundWindow();
  const DWORD previous_thread =
      previous ? GetWindowThreadProcessId(previous, nullptr) : 0;
  const DWORD own_thread = GetCurrentThreadId();
  const bool attached =
      previous_thread && previous_thread != own_thread &&
      AttachThreadInput(own_thread, previous_thread, TRUE) != FALSE;
  BringWindowToTop(g_host);
  const BOOL foreground = SetForegroundWindow(g_host);
  SetActiveWindow(g_host);
  SetFocus(g_host);
  if (attached)
    AttachThreadInput(own_thread, previous_thread, FALSE);
  Pump(120);
  g_foreground_available = foreground && GetForegroundWindow() == g_host;
  return OwnActiveWindow() && OwnForegroundWindow();
}

HWND CreateHost(const wchar_t* title, DWORD style, DWORD ex_style, int width,
                int height) {
  return CreateWindowExW(ex_style, kHostClass, title, style, 0, 0, width,
                         height, nullptr, nullptr, g_instance, nullptr);
}

// ---------------------------------------------------------------------------
// 1. Full-screen borderless host: no activation across the whole panel
//    lifecycle (Create / show / reposition / refresh / click / hide).
// ---------------------------------------------------------------------------
void TestLifecycle() {
  std::printf("-- lifecycle over borderless full-screen host --\n");
  UI ui;
  UIStyle style;
  FillBaseStyle(style);
  Context context = MakeContext();
  const Status status = MakeStatus();
  const int width = GetSystemMetrics(SM_CXSCREEN);
  const int height = GetSystemMetrics(SM_CYSCREEN);

  g_host = CreateHost(L"full-screen host", WS_POPUP, 0, width, height);
  CHECK(g_host != nullptr);
  if (!g_host)
    return;
  ShowWindow(g_host, SW_SHOW);
  CHECK(EstablishHost());
  CheckHostStaysActive("baseline");

  CHECK(ui.Create(g_host));
  g_panel = ui.hwnd();
  CheckPanelNoActivate("after Create");
  CHECK(GetWindow(g_panel, GW_OWNER) == g_host);
  CHECK((PanelExStyle() & WS_EX_TOPMOST) != 0);
  CheckHostStaysActive("after Create");

  ui.style() = style;
  ui.Update(context, status);
  CheckHostStaysActive("after Update");

  RECT anchor{width / 2 - 100, height / 2, width / 2 + 100, height / 2 + 30};
  ui.UpdateInputPosition(anchor);
  CheckHostStaysActive("after UpdateInputPosition");

  ui.Refresh();
  CheckPanelNoActivate("after Refresh");
  CheckHostStaysActive("after Refresh");

  ui.Show();
  Pump(60);
  CheckPanelNoActivate("after Show");
  CHECK(IsWindowVisible(g_panel) != FALSE);
  CheckHostStaysActive("after Show");

  // Reposition/refresh repeatedly; every SetWindowPos must keep the host
  // active and must keep WS_EX_NOACTIVATE on the popup.
  for (int i = 0; i < 4; ++i) {
    RECT moved = anchor;
    moved.left += i + 1;
    moved.right += i + 1;
    ui.UpdateInputPosition(moved);
    ui.Refresh();
    Pump(15);
    CheckPanelNoActivate("after reposition");
    CheckHostStaysActive("after reposition");
  }

  SendMessageW(g_panel, WM_SETTINGCHANGE, 0, 0);
  Pump(20);
  CheckPanelNoActivate("after theme refresh");
  CheckHostStaysActive("after theme refresh");

  // Mouse activation: the popup must answer MA_NOACTIVATE and the click
  // messages must not move activation away from the host.
  const LRESULT activated = SendMessageW(
      g_panel, WM_MOUSEACTIVATE, (WPARAM)g_host,
      MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN));
  CHECK(activated == MA_NOACTIVATE);
  SendMessageW(g_panel, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(20, 20));
  SendMessageW(g_panel, WM_LBUTTONUP, 0, MAKELPARAM(20, 20));
  Pump(20);
  CheckHostStaysActive("after mouse click messages");

  ui.Hide();
  Pump(20);
  CheckHostStaysActive("after Hide");
  CHECK((PanelExStyle() & WS_EX_NOACTIVATE) != 0);

  ui.Destroy(true);
  Pump(20);
  CheckHostStaysActive("after Destroy");
  CHECK(g_panel_activation_requests == 0);
  g_panel = nullptr;
  DestroyWindow(g_host);
  Pump(20);
  g_host = nullptr;
}

// ---------------------------------------------------------------------------
// 2. Host window replacement: the live owned popup must re-own to the new host
//    without being destroyed, losing WS_EX_NOACTIVATE or changing topmost.
// ---------------------------------------------------------------------------
void TestOwnerReparent() {
  std::printf("-- owned popup reparent --\n");
  const int width = GetSystemMetrics(SM_CXSCREEN);
  const int height = GetSystemMetrics(SM_CYSCREEN);
  g_host = CreateHost(L"full-screen host A", WS_POPUP, 0, width, height);
  HWND host2 = CreateHost(L"full-screen host B", WS_POPUP, 0, width, height);
  CHECK(g_host != nullptr && host2 != nullptr);
  if (!g_host || !host2)
    return;
  ShowWindow(g_host, SW_SHOW);
  CHECK(EstablishHost());

  UI ui;
  UIStyle style;
  FillBaseStyle(style);
  CHECK(ui.Create(g_host));
  g_panel = ui.hwnd();
  ui.style() = style;
  ui.Update(MakeContext(), MakeStatus());
  ui.UpdateInputPosition(RECT{width / 2 - 100, height / 2, width / 2 + 100,
                              height / 2 + 30});
  ui.Refresh();
  ui.Show();
  Pump(40);
  CHECK(GetWindow(g_panel, GW_OWNER) == g_host);
  const LONG_PTR before = PanelExStyle();

  // The host recreates its window (windowed <-> full-screen transition).
  CHECK(ui.Create(host2));
  Pump(20);
  CHECK(ui.hwnd() == g_panel);  // same HWND, no destroy/recreate
  CHECK(GetWindow(g_panel, GW_OWNER) == host2);
  CHECK((PanelExStyle() & WS_EX_NOACTIVATE) != 0);
  CHECK((PanelExStyle() & WS_EX_TOPMOST) == (before & WS_EX_TOPMOST));
  CheckHostStaysActive("after reparent");

  // Reparent back and idempotence: repeated Create with the same owner keeps
  // the same handle and no activation.
  CHECK(ui.Create(g_host));
  Pump(10);
  CHECK(ui.hwnd() == g_panel);
  CHECK(GetWindow(g_panel, GW_OWNER) == g_host);
  CheckHostStaysActive("after reparent back");
  CHECK(ui.Create(g_host));
  Pump(10);
  CHECK(ui.hwnd() == g_panel);
  CheckHostStaysActive("after idempotent Create");

  ui.Destroy(true);
  Pump(20);
  g_panel = nullptr;
  DestroyWindow(g_host);
  DestroyWindow(host2);
  Pump(20);
  g_host = nullptr;
}

// ---------------------------------------------------------------------------
// 3. Server-style status window: the popup is owned by the hidden, disabled
//    IPC window, not by the game host. Showing it must not activate it.
// ---------------------------------------------------------------------------
void TestHiddenOwnerStatus() {
  std::printf("-- hidden-owner status window --\n");
  const int width = GetSystemMetrics(SM_CXSCREEN);
  const int height = GetSystemMetrics(SM_CYSCREEN);
  g_host = CreateHost(L"game host", WS_POPUP, 0, width, height);
  HWND owner = CreateWindowExW(WS_EX_TRANSPARENT, kHostClass, L"hidden IPC",
                               WS_DISABLED, -32000, -32000, 1, 1, nullptr,
                               nullptr, g_instance, nullptr);
  CHECK(g_host != nullptr && owner != nullptr);
  if (!g_host || !owner)
    return;
  ShowWindow(g_host, SW_SHOW);
  CHECK(EstablishHost());
  CHECK(IsWindowVisible(owner) == FALSE);

  UI ui;
  UIStyle style;
  FillBaseStyle(style);
  CHECK(ui.Create(owner));
  g_panel = ui.hwnd();
  ui.style() = style;
  ui.Update(MakeContext(), MakeStatus());
  ui.UpdateInputPosition(RECT{width / 2 - 100, height / 2, width / 2 + 100,
                              height / 2 + 30});
  ui.Refresh();
  CheckHostStaysActive("hidden owner after Refresh");
  ui.Show();
  Pump(40);
  CheckPanelNoActivate("hidden owner after Show");
  CheckHostStaysActive("hidden owner after Show");
  ui.ShowWithTimeout(500);
  Pump(20);
  CheckHostStaysActive("hidden owner after ShowWithTimeout");
  ui.Hide();
  Pump(20);
  CheckHostStaysActive("hidden owner after Hide");

  ui.Destroy(true);
  Pump(20);
  g_panel = nullptr;
  DestroyWindow(owner);
  Pump(20);
  CheckHostStaysActive("after hidden owner destroy");
  DestroyWindow(g_host);
  Pump(20);
  g_host = nullptr;
}

// ---------------------------------------------------------------------------
// 4. Embedded settings preview: owned by the dialog, never topmost, and the
//    preview positioning must not activate anything.
// ---------------------------------------------------------------------------
void TestPreview() {
  std::printf("-- embedded preview --\n");
  g_host = CreateHost(L"settings dialog", WS_OVERLAPPEDWINDOW, 0, 640, 480);
  CHECK(g_host != nullptr);
  if (!g_host)
    return;
  ShowWindow(g_host, SW_SHOW);
  CHECK(EstablishHost());

  UI ui;
  UIStyle style;
  FillBaseStyle(style);
  CHECK(ui.Create(g_host, true));
  g_panel = ui.hwnd();
  ui.style() = style;
  ui.Update(MakeContext(), MakeStatus());
  ui.UpdateInputPosition(RECT{100, 100, 200, 120});
  ui.Refresh();
  ui.RepositionPreview();
  Pump(20);
  CheckPanelNoActivate("preview after Refresh");
  CHECK((PanelExStyle() & WS_EX_TOPMOST) == 0);
  CheckHostStaysActive("preview after RepositionPreview");
  ui.Show();
  Pump(20);
  CheckHostStaysActive("preview after Show");
  RECT rect{};
  CHECK(GetWindowRect(g_panel, &rect) != FALSE);
  CHECK(rect.bottom <= 0 || rect.top < 480);  // placed above the dialog
  ui.Hide();
  Pump(20);
  CheckHostStaysActive("preview after Hide");

  ui.Destroy(true);
  Pump(20);
  g_panel = nullptr;
  DestroyWindow(g_host);
  Pump(20);
  g_host = nullptr;
}

// ---------------------------------------------------------------------------
// 5. Full-screen candidate layout: the panel covers the work area but must
//    still never take activation from the host.
// ---------------------------------------------------------------------------
void TestFullScreenLayout() {
  std::printf("-- full-screen layout --\n");
  const int width = GetSystemMetrics(SM_CXSCREEN);
  const int height = GetSystemMetrics(SM_CYSCREEN);
  g_host = CreateHost(L"full-screen host", WS_POPUP, 0, width, height);
  CHECK(g_host != nullptr);
  if (!g_host)
    return;
  ShowWindow(g_host, SW_SHOW);
  CHECK(EstablishHost());

  UI ui;
  UIStyle style;
  FillBaseStyle(style);
  style.layout_type = UIStyle::LAYOUT_VERTICAL_FULLSCREEN;
  CHECK(ui.Create(g_host));
  g_panel = ui.hwnd();
  ui.style() = style;
  ui.Update(MakeContext(), MakeStatus());
  ui.UpdateInputPosition(RECT{0, 0, 1, 1});
  ui.Refresh();
  ui.Show();
  Pump(60);
  RECT panel_rect{};
  GetWindowRect(g_panel, &panel_rect);
  CHECK(panel_rect.right - panel_rect.left > width / 2);
  CheckPanelNoActivate("full-screen layout after Show");
  CheckHostStaysActive("full-screen layout after Show");
  ui.Refresh();
  Pump(20);
  CheckHostStaysActive("full-screen layout after Refresh");
  ui.Hide();
  Pump(20);
  CheckHostStaysActive("full-screen layout after Hide");

  ui.Destroy(true);
  Pump(20);
  g_panel = nullptr;
  DestroyWindow(g_host);
  Pump(20);
  g_host = nullptr;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  bool force_interactive = false;
  for (int i = 1; i < argc; ++i) {
    if (std::wstring(argv[i]) == L"--interactive")
      force_interactive = true;
  }

  // Isolate activation state on a private desktop. This keeps the harness from
  // touching the interactive desktop's foreground window (a running game or
  // the user's current application). Windows on a private desktop are not
  // displayed, and the per-thread active/focus state is still real.
  if (!force_interactive) {
    HDESK desktop = CreateDesktopW(L"EndfieldFocusReview", nullptr, nullptr, 0,
                                   GENERIC_ALL, nullptr);
    if (desktop) {
      if (SetThreadDesktop(desktop)) {
        g_private_desktop = true;
        std::printf("desktop: private (EndfieldFocusReview)\n");
      } else {
        std::printf("desktop: SetThreadDesktop failed err=%lu\n",
                    GetLastError());
      }
    } else {
      std::printf("desktop: CreateDesktop failed err=%lu\n", GetLastError());
    }
  }
  if (!g_private_desktop)
    std::printf("desktop: interactive\n");

  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(com)) {
    std::printf("COM initialization failed 0x%lx\n", (unsigned long)com);
    return 100;
  }
  const HRESULT devices = DeviceResources::Get().EnsureInitialized();
  if (FAILED(devices)) {
    std::printf("D3D/D2D device initialization failed 0x%lx\n",
                (unsigned long)devices);
    return 101;
  }
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  SetWeaselLogLevel(1);
  g_instance = GetModuleHandleW(nullptr);

  WNDCLASSW wc = {};
  wc.lpfnWndProc = HostProc;
  wc.hInstance = g_instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kHostClass;
  if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
    std::printf("host class registration failed %lu\n", GetLastError());
    return 102;
  }

  HHOOK hook = SetWindowsHookExW(WH_CBT, CbtProc, nullptr,
                                 GetCurrentThreadId());

  std::printf("TestFullscreenFocus\n");
  TestLifecycle();
  TestOwnerReparent();
  TestHiddenOwnerStatus();
  TestPreview();
  TestFullScreenLayout();

  if (hook)
    UnhookWindowsHookEx(hook);
  std::printf("\n%d/%d checks passed, %d failed.\n", g_total - g_failed,
              g_total, g_failed);
  std::printf("foreground window observed on this desktop: %s\n",
              g_foreground_available ? "host" : "unavailable/isolated");
  std::printf("activation requests seen: %d, focus requests seen: %d, "
              "panel activation requests: %d\n",
              g_activate_events, g_focus_events, g_panel_activation_requests);
  return g_failed;
}