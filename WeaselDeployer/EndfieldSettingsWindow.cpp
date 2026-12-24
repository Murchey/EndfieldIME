#include "stdafx.h"
#include "EndfieldSettingsWindow.h"

#include "ManagementService.h"

#include <EndfieldAppearance.h>
#include <EndfieldCandidateFont.h>
#include <WeaselConstants.h>
#include <WeaselUI.h>
#include <WeaselUtility.h>
#include <WeaselStyleColor.h>
#include <RimeWithWeasel.h>
#include "../WeaselUI/EndfieldContours.h"
#include "../WeaselUI/EndfieldMotion.h"
#include "UIStyleSettings.h"
#include "resource.h"

#include <commctrl.h>
#include <commdlg.h>
#include <uxtheme.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")

namespace weasel::deployer {

struct DeployProgressSession::State {
  std::mutex mutex;
  DeployProgressTheme theme;
  std::wstring heading;
  std::wstring stage_text;
  std::wstring detail;
  int index = 1;
  int total = 4;
  bool failed = false;
  bool closing = false;
  // Parent/owner is deliberately not stored: the progress window is always a
  // top-level popup, so no cross-thread owner relationship is ever created.
  HWND window = nullptr;
  HANDLE ready = nullptr;
  std::thread thread;
  RECT bounds{};
  ULONGLONG started = 0;
  HFONT font_eyebrow = nullptr;
  HFONT font_heading = nullptr;
  HFONT font_ui = nullptr;
  HFONT font_small = nullptr;
  HFONT font_num = nullptr;
};

namespace {

constexpr wchar_t kWindowTitle[] = L"EndfieldIME | 设置";
constexpr wchar_t kInstallTitle[] = L"EndfieldIME | 安装输入方案";
constexpr int kBaseWidth = 1120;
constexpr int kBaseHeight = 720;
constexpr int kMinWidth = 1000;
constexpr int kMinHeight = 660;
constexpr int kNavWidth = 248;
constexpr int kAlways = 99;
constexpr UINT kActivateSettings = WM_APP + 143;

enum : int {
  kNavFirst = 3001,
  kNavLast = kNavFirst + static_cast<int>(SettingsPage::Personalization),

  kThemeEndfield = 3020,
  kThemeClassic,
  kColorSystem = 3030,
  kColorLight,
  kColorDark,
  kSchemeTargetLight = 3040,
  kSchemeTargetDark,
  kSchemeList,
  kLayoutInherit = 3050,
  kLayoutVertical,
  kLayoutHorizontal,
  kLayoutVerticalText,
  kFullscreen,
  kInheritFont,
  kFontPoint,
  kLargeFont,
  kContours,
  kMotionOff = 3060,
  kMotionLight,
  kMotionFull,
  kSaveAppearance = 3070,
  kResetAppearance,
  kReplayPreview,

  kSchemaList = 3100,
  kSchemaDesc,
  kSchemaHotkeys,
  kSchemaApply,
  kSchemaToggle,
  kImportFolder,
  kImportFile,
  kImportPackage,
  kSchemaRefresh,

  kDictList = 3200,
  kDictBackup,
  kDictRestore,
  kDictExport,
  kDictImport,
  kDictRefresh,

  kBackupList = 3300,
  kBackupAll,
  kBackupNone,
  kBackupCreate,
  kBackupPick,
  kBackupRestore,
  kBackupCancel,
  kBackupRefresh,

  kClassicSettings = 3400,
  kOpenDataFolder,
  kFontLicense,
  kChangeDataFolder,

  kInlinePreedit = 3500,
  kTextHighlight,
  kHighlightColor,
  kHighlightColorDark,
  kCandidateCount,
  kImportCandidateFont,
  kResetCandidateFont,
  kSavePersonalization,
  kCandidateSpacing = 3510,
  kInputStats = 3520,
};

struct NavDef {
  const wchar_t* number;
  const wchar_t* english;
  const wchar_t* chinese;
};

constexpr NavDef kNavs[] = {
    {L"01", L"APPEARANCE", L"外观与动效"},
    {L"02", L"SCHEMAS", L"方案与导入"},
    {L"03", L"DICTIONARY", L"用户词典"},
    {L"04", L"BACKUP", L"备份与恢复"},
    {L"05", L"ADVANCED", L"高级与兼容"},
    {L"06", L"PERSONALIZATION", L"输入与候选"},
};

constexpr const wchar_t* kPageEnglish[] = {L"APPEARANCE", L"SCHEMAS",
                                           L"DICTIONARY", L"BACKUP",
                                           L"ADVANCED", L"PERSONALIZATION"};
constexpr const wchar_t* kPageChinese[] = {L"外观与动效", L"方案与导入",
                                           L"用户词典", L"备份与恢复",
                                           L"高级与兼容", L"输入与候选"};

struct Palette {
  COLORREF paper = RGB(0xf4, 0xf4, 0xf2);
  COLORREF panel = RGB(0xff, 0xff, 0xff);
  COLORREF ink = RGB(0x16, 0x16, 0x16);
  COLORREF ink2 = RGB(0x5c, 0x5c, 0x5c);
  COLORREF rule = RGB(0xd9, 0xd9, 0xd6);
  COLORREF chip = RGB(0xe4, 0xe4, 0xe0);
  COLORREF signal = RGB(0xff, 0xfa, 0x00);
  COLORREF onSignal = RGB(0x16, 0x16, 0x16);
  COLORREF trace = RGB(0x16, 0x16, 0x16);
  COLORREF danger = RGB(0xb3, 0x26, 0x1e);
  COLORREF nav = RGB(0x16, 0x16, 0x16);
  COLORREF navText = RGB(0xed, 0xed, 0xed);
  COLORREF navMuted = RGB(0x8d, 0x8d, 0x8a);
  COLORREF navHover = RGB(0x29, 0x29, 0x27);
  bool dark = false;
  bool high_contrast = false;
};

COLORREF Blend(COLORREF a, COLORREF b, double amount) {
  const auto mix = [amount](int x, int y) {
    return static_cast<int>(std::lround(x * (1.0 - amount) + y * amount));
  };
  return RGB(mix(GetRValue(a), GetRValue(b)),
             mix(GetGValue(a), GetGValue(b)),
             mix(GetBValue(a), GetBValue(b)));
}

std::wstring WindowText(HWND window) {
  const int length = GetWindowTextLengthW(window);
  std::wstring value(static_cast<size_t>(length) + 1, L'\0');
  if (length > 0)
    GetWindowTextW(window, value.data(), length + 1);
  value.resize(static_cast<size_t>(length));
  return value;
}

UINT WindowDpi(HWND window) {
  using GetDpi = UINT(WINAPI*)(HWND);
  static auto get_dpi = reinterpret_cast<GetDpi>(
      GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
  if (get_dpi)
    return get_dpi(window);
  HDC dc = GetDC(window);
  const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
  if (dc)
    ReleaseDC(window, dc);
  return dpi > 0 ? static_cast<UINT>(dpi) : 96;
}

std::wstring FormatBytes(uintmax_t bytes) {
  wchar_t buffer[64] = {};
  if (bytes >= 1024ull * 1024ull)
    swprintf_s(buffer, L"%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  else if (bytes >= 1024ull)
    swprintf_s(buffer, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
  else
    swprintf_s(buffer, L"%llu B", static_cast<unsigned long long>(bytes));
  return buffer;
}

bool SystemDarkMode() {
  return IsUserDarkMode() != FALSE;
}

// ---------------------------------------------------------------------------
// Deployment progress window
//
// The deployment transaction stays on the caller's thread, so Rime, the
// maintenance marker and the rollback path keep exactly their original thread
// affinity. Only this window lives on a dedicated UI thread: it paints,
// animates and stays draggable while the synchronous deployment runs. Stages
// are real (saving, deploying, resuming); the bar is indeterminate, because a
// deployment has no honest percentage to show.

constexpr wchar_t kDeployProgressClass[] = L"EndfieldDeployProgressWindow";
constexpr wchar_t kDeployProgressTitle[] = L"EndfieldIME | 部署进度";
constexpr UINT kDeployStageMessage = WM_APP + 221;
constexpr UINT kDeployCloseMessage = WM_APP + 222;
constexpr int kDeployStatusControl = 4201;
constexpr int kDeployWidth = 540;
constexpr int kDeployHeight = 264;
constexpr int kDeployStageTotal = 4;
constexpr UINT kDeployTimer = 1;
constexpr UINT kDeployTimerPeriod = 40;

int DeployPx(int value, UINT dpi) {
  return MulDiv(value, static_cast<int>(dpi), 96);
}

std::wstring DeployStageLabel(DeployStage stage, int* index) {
  switch (stage) {
    case DeployStage::Preparing:
      if (index) *index = 1;
      return L"正在准备部署";
    case DeployStage::ApplyingSelection:
      if (index) *index = 2;
      return L"正在保存方案选择";
    case DeployStage::Deploying:
      if (index) *index = 3;
      return L"正在编译并部署输入方案";
    case DeployStage::Resuming:
      if (index) *index = 4;
      return L"正在恢复输入服务";
  }
  return L"正在部署";
}

// Loads Saira once for the whole process; the installer exits soon after, so
// the font resource intentionally lives until process exit.
std::wstring DeployResolveLatinFace(const std::wstring& requested) {
  if (!requested.empty())
    return requested;
  static std::once_flag once;
  static std::wstring face = L"Bahnschrift";
  std::call_once(once, [] {
    const HRSRC resource =
        FindResourceW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDR_SAIRA_FONT),
                      RT_RCDATA);
    if (!resource)
      return;
    const DWORD size = SizeofResource(nullptr, resource);
    const HGLOBAL loaded = LoadResource(nullptr, resource);
    void* data = loaded ? LockResource(loaded) : nullptr;
    if (!data || !size)
      return;
    DWORD count = 0;
    if (AddFontMemResourceEx(data, size, nullptr, &count) && count)
      face = L"Saira";
  });
  return face;
}

struct DeployPaintData {
  DeployProgressTheme theme;
  std::wstring heading;
  std::wstring stage;
  std::wstring detail;
  int index = 0;
  int total = 0;
  bool failed = false;
  ULONGLONG elapsed = 0;
};

void DeployDrawText(HDC dc, HFONT font, const std::wstring& text, RECT rect,
                    COLORREF color, UINT flags, int extra = 0) {
  if (text.empty())
    return;
  HGDIOBJ old = SelectObject(dc, font);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, color);
  SetTextCharacterExtra(dc, extra);
  DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, flags);
  SetTextCharacterExtra(dc, 0);
  if (old)
    SelectObject(dc, old);
}

void DeployDrawRule(HDC dc, int x1, int y, int x2, COLORREF color) {
  HPEN pen = CreatePen(PS_SOLID, 1, color);
  HGDIOBJ old = SelectObject(dc, pen);
  MoveToEx(dc, x1, y, nullptr);
  LineTo(dc, x2, y);
  SelectObject(dc, old);
  DeleteObject(pen);
}

void DeployHatch(HDC dc, const RECT& rect, COLORREF color, UINT dpi) {
  const int step = (std::max)(3, DeployPx(6, dpi));
  const int height = rect.bottom - rect.top;
  HPEN pen = CreatePen(PS_SOLID, 1, color);
  HGDIOBJ old = SelectObject(dc, pen);
  for (int x = rect.left - height; x < rect.right; x += step) {
    MoveToEx(dc, x, rect.bottom, nullptr);
    LineTo(dc, x + height, rect.top);
  }
  SelectObject(dc, old);
  DeleteObject(pen);
}

void DeployCreateFonts(DeployProgressSession::State* state, UINT dpi) {
  const auto font = [dpi](int px, int weight, const wchar_t* face) {
    return CreateFontW(-DeployPx(px, dpi), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
  };
  state->font_eyebrow =
      font(11, FW_SEMIBOLD, state->theme.latin_face.c_str());
  state->font_heading = font(20, FW_BOLD, L"Microsoft YaHei");
  state->font_ui = font(14, FW_SEMIBOLD, L"Microsoft YaHei");
  state->font_small = font(12, FW_NORMAL, L"Microsoft YaHei");
  state->font_num = font(13, FW_NORMAL, state->theme.latin_face.c_str());
}

void DeployDestroyFonts(DeployProgressSession::State* state) {
  for (HFONT* font : {&state->font_eyebrow, &state->font_heading,
                      &state->font_ui, &state->font_small,
                      &state->font_num}) {
    if (*font)
      DeleteObject(*font);
    *font = nullptr;
  }
}

void DeploySyncStatusText(HWND window, DeployProgressSession::State* state) {
  if (!state)
    return;
  std::wstring text;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    text = state->failed ? std::wstring(L"部署失败") : state->stage_text;
    if (state->failed && !state->detail.empty())
      text += L" │ " + state->detail;
  }
  if (HWND status = GetDlgItem(window, kDeployStatusControl))
    SetWindowTextW(status, text.c_str());
}

void DeployPaintWindow(HWND window, DeployProgressSession::State* state) {
  PAINTSTRUCT paint{};
  HDC target = BeginPaint(window, &paint);
  RECT rect{};
  GetClientRect(window, &rect);
  DeployPaintData data;
  if (state) {
    std::lock_guard<std::mutex> lock(state->mutex);
    data.theme = state->theme;
    data.heading = state->heading;
    data.stage = state->stage_text;
    data.detail = state->detail;
    data.index = state->index;
    data.total = state->total;
    data.failed = state->failed;
    data.elapsed = GetTickCount64() - state->started;
  }
  if (rect.right <= 0 || rect.bottom <= 0) {
    EndPaint(window, &paint);
    return;
  }
  HDC dc = CreateCompatibleDC(target);
  HBITMAP bitmap = CreateCompatibleBitmap(target, rect.right, rect.bottom);
  HGDIOBJ old_bitmap = dc ? SelectObject(dc, bitmap) : nullptr;
  const UINT dpi = WindowDpi(window);
  const auto px = [dpi](int value) { return DeployPx(value, dpi); };
  const DeployProgressTheme& theme = data.theme;
  const int left = px(28);
  const int right = rect.right - px(28);

  HBRUSH paper = CreateSolidBrush(theme.paper);
  FillRect(dc, &rect, paper);
  DeleteObject(paper);
  HBRUSH frame = CreateSolidBrush(theme.ink);
  FrameRect(dc, &rect, frame);
  DeleteObject(frame);

  DeployDrawText(dc, state ? state->font_eyebrow : nullptr, L"// DEPLOY",
                 {left, px(20), right, px(38)}, theme.ink2,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, px(2));
  DeployDrawText(dc, state ? state->font_heading : nullptr, data.heading,
                 {left, px(40), right, px(76)}, theme.ink,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                     DT_END_ELLIPSIS);
  DeployDrawRule(dc, left, px(92), right, theme.rule);

  const int stage_top = px(104);
  const int stage_bottom = px(132);
  int stage_left = left;
  if (data.failed) {
    HBRUSH accent = CreateSolidBrush(theme.signal);
    FillRect(dc,
             &RECT{left, stage_top + px(2), left + px(3), stage_bottom - px(2)},
             accent);
    DeleteObject(accent);
    stage_left = left + px(12);
  }
  DeployDrawText(dc, state ? state->font_ui : nullptr, data.stage,
                 {stage_left, stage_top, right - px(108), stage_bottom},
                 theme.ink,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  if (data.index > 0 && data.total > 0) {
    wchar_t counter[32] = {};
    swprintf_s(counter, L"%02d / %02d", data.index, data.total);
    DeployDrawText(dc, state ? state->font_num : nullptr, counter,
                   {right - px(104), stage_top, right, stage_bottom},
                   theme.ink2,
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  }

  const RECT track{left, px(146), right, px(152)};
  HBRUSH chip = CreateSolidBrush(theme.chip);
  FillRect(dc, &track, chip);
  DeleteObject(chip);
  if (!theme.high_contrast) {
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, track.left, track.top, track.right, track.bottom);
    DeployHatch(dc, track, Blend(theme.chip, theme.ink, 0.18), dpi);
    RestoreDC(dc, saved);
  }
  if (!data.failed && !theme.high_contrast) {
    const int width = track.right - track.left;
    const int segment = (std::max)(px(26), width * 28 / 100);
    const double phase =
        theme.animate ? static_cast<double>(data.elapsed % 1300) / 1300.0 : 0.18;
    const int x = track.left +
                  static_cast<int>((width - segment) * phase);
    HBRUSH signal = CreateSolidBrush(theme.signal);
    FillRect(dc, &RECT{x, track.top, x + segment, track.bottom}, signal);
    DeleteObject(signal);
  }

  if (data.failed && !data.detail.empty()) {
    DeployDrawText(dc, state ? state->font_small : nullptr, data.detail,
                   {left, px(164), right, px(206)}, theme.ink2,
                   DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS);
  }
  DeployDrawRule(dc, left, px(214), right, theme.rule);
  DeployDrawText(dc, state ? state->font_small : nullptr,
                 data.failed ? L"部署未完成；重试会重新保存方案并部署。"
                             : L"完成后窗口自动关闭；请保持 EndfieldIME 运行。",
                 {left, px(222), right - px(176), px(250)}, theme.ink2,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  wchar_t elapsed[64] = {};
  swprintf_s(elapsed, L"已用 %llu 秒",
             static_cast<unsigned long long>(data.elapsed / 1000));
  DeployDrawText(dc, state ? state->font_num : nullptr, elapsed,
                 {right - px(166), px(222), right, px(250)}, theme.ink2,
                 DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

  BitBlt(target, 0, 0, rect.right, rect.bottom, dc, 0, 0, SRCCOPY);
  if (old_bitmap)
    SelectObject(dc, old_bitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
  EndPaint(window, &paint);
}

LRESULT CALLBACK DeployProgressProc(HWND window,
                                    UINT message,
                                    WPARAM wparam,
                                    LPARAM lparam) {
  auto* state = reinterpret_cast<DeployProgressSession::State*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  switch (message) {
    case WM_NCCREATE: {
      auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
      SetWindowLongPtrW(window, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(create->lpCreateParams));
      // Default processing is what copies CREATESTRUCT::lpszName into the
      // window text and completes non-client initialisation. Swallowing the
      // message leaves the caption unset, so the window has no readable title
      // even inside this process.
      return DefWindowProcW(window, message, wparam, lparam);
    }
    case WM_CREATE:
      if (!state)
        return -1;
      DeployCreateFonts(state, WindowDpi(window));
      if (HWND status = CreateWindowExW(
              0, L"STATIC", L"", WS_CHILD, 0, 0, 0, 0, window,
              reinterpret_cast<HMENU>(static_cast<INT_PTR>(kDeployStatusControl)),
              GetModuleHandleW(nullptr), nullptr)) {
        SendMessageW(status, WM_SETFONT,
                     reinterpret_cast<WPARAM>(state->font_small), TRUE);
        ShowWindow(status, SW_HIDE);
        DeploySyncStatusText(window, state);
      }
      // Elapsed time is real data, so the timer runs even when motion is
      // reduced; the indeterminate bar itself only moves when motion allows it.
      SetTimer(window, kDeployTimer,
               state->theme.animate ? kDeployTimerPeriod : 200, nullptr);
      return 0;
    case kDeployStageMessage:
      DeploySyncStatusText(window, state);
      InvalidateRect(window, nullptr, FALSE);
      return 0;
    case WM_TIMER:
      if (wparam == kDeployTimer) {
        InvalidateRect(window, nullptr, FALSE);
        return 0;
      }
      break;
    case WM_DPICHANGED: {
      if (!state)
        return 0;
      DeployDestroyFonts(state);
      DeployCreateFonts(state, HIWORD(wparam));
      const auto* bounds = reinterpret_cast<const RECT*>(lparam);
      SetWindowPos(window, nullptr, bounds->left, bounds->top,
                   bounds->right - bounds->left, bounds->bottom - bounds->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      InvalidateRect(window, nullptr, FALSE);
      return 0;
    }
    case WM_PAINT:
      DeployPaintWindow(window, state);
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_NCHITTEST:
      // The window has no caption; letting the body act as one keeps it
      // movable, which is also how a user confirms it is still responsive.
      return HTCAPTION;
    case WM_CLOSE:
      // Closing is owned by the deployment caller, never by the X key.
      return 0;
    case kDeployCloseMessage:
      KillTimer(window, kDeployTimer);
      DestroyWindow(window);
      return 0;
    case WM_DESTROY:
      KillTimer(window, kDeployTimer);
      if (state) {
        DeployDestroyFonts(state);
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->window == window)
          state->window = nullptr;
      }
      PostQuitMessage(0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

void DeployRegisterClass() {
  static std::once_flag once;
  std::call_once(once, [] {
    WNDCLASSEXW info{sizeof(WNDCLASSEXW)};
    info.style = 0;
    info.lpfnWndProc = DeployProgressProc;
    info.hInstance = GetModuleHandleW(nullptr);
    info.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    info.lpszClassName = kDeployProgressClass;
    RegisterClassExW(&info);
  });
}

RECT DeployBounds(HWND owner, UINT dpi) {
  const int width = DeployPx(kDeployWidth, dpi);
  const int height = DeployPx(kDeployHeight, dpi);
  RECT area{};
  if (!owner || !GetWindowRect(owner, &area)) {
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY),
                        &monitor))
      area = monitor.rcWork;
    else
      area = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN),
                  GetSystemMetrics(SM_CYSCREEN)};
  }
  const int x = area.left + ((area.right - area.left) - width) / 2;
  const int y = area.top + ((area.bottom - area.top) - height) / 2;
  return RECT{x, y, x + width, y + height};
}

void DeployRunThread(std::shared_ptr<DeployProgressSession::State> state) {
  DeployRegisterClass();
  const RECT bounds = state->bounds;
  const DWORD ex_style = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
  const DWORD style = WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
  const int width = bounds.right - bounds.left;
  const int height = bounds.bottom - bounds.top;
  // Never parent this window to the owner dialog. The owner lives on the
  // deployment thread, which is inside the deployment call and therefore not
  // pumping messages; a cross-thread owner would make every synchronous call
  // the system sends between the two windows wait on that stalled thread.
  // Positioning already came from DeployBounds(owner, dpi) on the caller.
  const auto signal_ready = [state] {
    if (state->ready)
      SetEvent(state->ready);
  };
  HWND window = CreateWindowExW(
      ex_style, kDeployProgressClass, kDeployProgressTitle, style, bounds.left,
      bounds.top, width, height, nullptr, nullptr, GetModuleHandleW(nullptr),
      state.get());
  if (!window) {
    signal_ready();
    return;
  }
  bool closing = false;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    if (state->closing)
      closing = true;
    else
      state->window = window;
  }
  if (closing) {
    DestroyWindow(window);
    signal_ready();
    return;
  }
  // The no-owner installation path initially has no window DPI. Resolve it
  // from the created window before showing it, using the same logical size
  // as the painter so the footer remains visible at every display scale.
  const UINT dpi = WindowDpi(window);
  const int scaled_width = DeployPx(kDeployWidth, dpi);
  const int scaled_height = DeployPx(kDeployHeight, dpi);
  SetWindowPos(window, nullptr,
               bounds.left + (width - scaled_width) / 2,
               bounds.top + (height - scaled_height) / 2,
               scaled_width, scaled_height, SWP_NOZORDER | SWP_NOACTIVATE);
  ShowWindow(window, SW_SHOWNOACTIVATE);
  UpdateWindow(window);
  // Every exit path above and below signals "ready", so the caller can never
  // wait forever on a window thread that failed to create anything. Readiness
  // is published only once the window is shown and registered in the shared
  // state, so the caller cannot observe a window that is not yet usable.
  signal_ready();
  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
}

void DeployPublish(const std::shared_ptr<DeployProgressSession::State>& state,
                   const std::wstring& text,
                   int index,
                   int total,
                   bool failed,
                   const std::wstring& detail) {
  if (!state)
    return;
  HWND window = nullptr;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    if (!text.empty())
      state->stage_text = text;
    if (index > 0)
      state->index = index;
    if (total > 0)
      state->total = total;
    state->failed = failed;
    state->detail = detail;
    window = state->window;
  }
  if (window)
    PostMessageW(window, kDeployStageMessage, 0, 0);
}

void DeployClose(const std::shared_ptr<DeployProgressSession::State>& state) {
  if (!state)
    return;
  HWND window = nullptr;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    state->closing = true;
    window = state->window;
  }
  if (window)
    PostMessageW(window, kDeployCloseMessage, 0, 0);
  if (state->thread.joinable())
    state->thread.join();
  if (state->ready) {
    CloseHandle(state->ready);
    state->ready = nullptr;
  }
}

class SettingsWindow {
 public:
  SettingsWindow(HWND owner,
                 const ManagementCenterCallbacks& callbacks,
                 SettingsPage initial,
                 bool install_picker = false,
                 std::vector<std::string>* install_selection = nullptr)
      : owner_(owner),
        callbacks_(callbacks),
        page_(initial),
        install_picker_(install_picker),
        install_selection_(install_selection) {}
  ~SettingsWindow() {
    preview_.reset();
    DestroyFonts();
    DestroyBrushes();
    if (font_resource_)
      RemoveFontMemResourceEx(font_resource_);
  }

  INT_PTR DoModal() {
    BuildTemplate();
    const INT_PTR result = DialogBoxIndirectParamW(
        GetModuleHandleW(nullptr),
        reinterpret_cast<const DLGTEMPLATE*>(template_.data()), owner_, Proc,
        reinterpret_cast<LPARAM>(this));
    return result;
  }

 private:
  static constexpr DWORD kDialogStyle =
      WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX |
      WS_CLIPCHILDREN | DS_SETFONT | DS_MODALFRAME;

  static LRESULT CALLBACK ButtonSubclass(HWND window,
                                         UINT message,
                                         WPARAM wparam,
                                         LPARAM lparam,
                                         UINT_PTR id,
                                         DWORD_PTR ref);

  static LRESULT CALLBACK ListSubclass(HWND window,
                                       UINT message,
                                       WPARAM wparam,
                                       LPARAM lparam,
                                       UINT_PTR id,
                                       DWORD_PTR ref);

  const wchar_t* Title() const {
    return install_picker_ ? kInstallTitle : kWindowTitle;
  }

  static INT_PTR CALLBACK Proc(HWND dialog,
                               UINT message,
                               WPARAM wparam,
                               LPARAM lparam) {
    auto* self = reinterpret_cast<SettingsWindow*>(
        GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
      self = reinterpret_cast<SettingsWindow*>(lparam);
      SetWindowLongPtrW(dialog, DWLP_USER,
                        reinterpret_cast<LONG_PTR>(self));
      self->dialog_ = dialog;
      self->Init();
      return TRUE;
    }
    if (!self)
      return FALSE;
    switch (message) {
      case kActivateSettings:
        ShowWindow(dialog, IsIconic(dialog) ? SW_RESTORE : SW_SHOW);
        SetWindowPos(dialog, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(dialog);
        self->SetFocusForPage();
        return TRUE;
      case WM_MOUSEWHEEL:
        // The wheel follows the focused window, and inside a dialog that is the
        // dialog itself. Forward it to the list under the pointer so the picker
        // scrolls without requiring a click on the list first.
        if (self->ForwardWheelToCursor(
                static_cast<int>(static_cast<short>(HIWORD(wparam))), lparam))
          return TRUE;
        return FALSE;
      case WM_COMMAND:
        return self->OnCommand(LOWORD(wparam), HIWORD(wparam));
      case WM_PAINT:
        self->OnPaint();
        return TRUE;
      case WM_ERASEBKGND:
        return TRUE;
      case WM_DRAWITEM:
        return self->OnDrawItem(reinterpret_cast<DRAWITEMSTRUCT*>(lparam));
      case WM_CTLCOLORLISTBOX:
      case WM_CTLCOLOREDIT:
        return reinterpret_cast<INT_PTR>(self->OnCtlColor(reinterpret_cast<HDC>(wparam)));
      case WM_CTLCOLORSTATIC:
        return reinterpret_cast<INT_PTR>(self->OnCtlColor(reinterpret_cast<HDC>(wparam)));
      case WM_SIZE:
        self->OnSize();
        return TRUE;
      case WM_WINDOWPOSCHANGED:
        self->PositionPreview();
        return FALSE;
      case WM_GETMINMAXINFO:
        self->OnMinMaxInfo(reinterpret_cast<MINMAXINFO*>(lparam));
        return TRUE;
      case WM_DPICHANGED:
        self->OnDpiChanged(HIWORD(wparam),
                           reinterpret_cast<RECT*>(lparam));
        return TRUE;
      case WM_SETTINGCHANGE:
      case WM_THEMECHANGED:
      case WM_DISPLAYCHANGE:
        self->OnSystemAppearanceChanged();
        return TRUE;
      case WM_CLOSE:
        self->RequestClose();
        return TRUE;
      case WM_DESTROY:
        self->OnDestroy();
        return TRUE;
      default:
        return FALSE;
    }
  }

  static void AppendWord(std::vector<BYTE>& bytes, WORD value) {
    const size_t offset = bytes.size();
    bytes.resize(offset + sizeof(value));
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
  }

  static void AppendWide(std::vector<BYTE>& bytes, const wchar_t* value) {
    for (; *value; ++value)
      AppendWord(bytes, static_cast<WORD>(*value));
    AppendWord(bytes, 0);
  }

  static void AlignDword(std::vector<BYTE>& bytes) {
    while ((bytes.size() & 3) != 0)
      bytes.push_back(0);
  }

  void BuildTemplate() {
    DLGTEMPLATE dialog{};
    dialog.style = kDialogStyle | WS_VISIBLE;
    dialog.cdit = 0;
    dialog.cx = 620;
    dialog.cy = 420;
    template_.resize(sizeof(dialog));
    std::memcpy(template_.data(), &dialog, sizeof(dialog));
    AppendWord(template_, 0);
    AppendWord(template_, 0);
    AppendWide(template_, Title());
    AppendWord(template_, 9);
    AppendWide(template_, L"Microsoft YaHei UI");
  }

  void Init();
  void OnDestroy();
  void RequestClose();
  void OnPaint();
  void Layout();
  void LayoutInstallPicker(const RECT& content);
  void DrawInstallPicker(HDC dc, const RECT& content);
  void ToggleSchemaSelection(int index);
  void OnSchemaListClick(HWND list, LPARAM lparam);
  bool ForwardWheelToCursor(int delta, LPARAM screen_point);
  static void ResetOwnerDrawList(HWND list, int row_height);
  void OnSize();
  void PositionPreview();
  void OnMinMaxInfo(MINMAXINFO* info);
  void OnDpiChanged(int dpi, const RECT* suggested);
  void OnSystemAppearanceChanged();
  bool OnCommand(int id, int notification);
  bool OnDrawItem(const DRAWITEMSTRUCT* item);
  HBRUSH OnCtlColor(HDC dc);

  int S(int value) const {
    return MulDiv(static_cast<int>(std::lround(value * scale_)), dpi_, 96);
  }
  void UpdateLayoutScale();
  void CenterWindow(HWND window, HWND owner);
  void SyncAppearanceControls();
  void UpdateThemeAfterDraft();

  void LoadSaira();
  void CreateFonts();
  void DestroyFonts();
  void InitPalette();
  void RecreateBrushes();
  void DestroyBrushes();
  void ApplyWindowTheme();
  void ApplyListTheme();

  void CreateControls();
  HWND AddButton(int id, SettingsPage page, const wchar_t* text);
  HWND AddList(int id, SettingsPage page, bool multi_select);
  HWND AddEdit(int id, SettingsPage page, DWORD style);
  void Place(int id, const RECT& rect);
  void ShowForPage();
  void SwitchPage(SettingsPage page);
  void UpdateNavChecks();
  void UpdateControlState();
  void SetDefaultButton();
  void SetFocusForPage();

  void LoadAppearance();
  void LoadStyleSettings();
  void ReloadBaseStyles();
  void PopulateSchemes();
  void UpdateSchemeSelection();
  void ReadDraft();
  void ResetDraft();
  void UpdatePreview();
  void SaveAppearance();
  void PickHighlightColor(bool dark);
  void ChangeCandidateFont(bool restore);
  void LoadCandidateFontLabel();

  void ReloadSchemas();
  void PopulateSchemas();
  void UpdateSchemaDetails();
  void ApplySchemaSelection();
  void ImportRecipes(bool folder);
  void ImportRecipePackage();

  void ReloadDictionaries();
  void PopulateDictionaries();
  void UpdateDictionaryDetails();
  void BackupDictionary();
  void RestoreDictionary();
  void ExportDictionary();
  void ImportDictionary();

  void ReloadBackupFiles();
  void PopulateBackupList();
  void CreateBackupArchive();
  void ReadBackupManifest();
  void RestoreBackupArchive();
  void ExitRestoreMode();
  std::vector<std::wstring> SelectedBackupNames() const;

  void OpenClassicSettings();
  void OpenDataFolder();
  void ChangeDataFolder();
  void ShowFontLicense();

  void SetStatus(std::wstring text, bool error = false);
  DeployProgressTheme DeployTheme() const;
  bool BeginBusy(const std::wstring& text);
  void EndBusy();

  void DrawNav(HDC dc, const RECT& rect);
  void DrawHeader(HDC dc, const RECT& rect);
  void DrawAppearance(HDC dc, const RECT& content);
  void DrawSchemas(HDC dc, const RECT& content);
  void DrawDictionary(HDC dc, const RECT& content);
  void DrawBackup(HDC dc, const RECT& content);
  void DrawEmptyState(HDC dc, const RECT& frame, const wchar_t* message);
  void DrawAdvanced(HDC dc, const RECT& content);
  void DrawPersonalization(HDC dc, const RECT& content);
  void DrawFooter(HDC dc, const RECT& content);
  void DrawSection(HDC dc, int x, int y, const wchar_t* english,
                   const wchar_t* chinese);
  void DrawTextIn(HDC dc, HFONT font, const std::wstring& text,
                  RECT rect, COLORREF color, UINT flags = DT_LEFT | DT_VCENTER |
                                                            DT_SINGLELINE |
                                                            DT_NOPREFIX,
                  int extra = 0);
  void DrawRule(HDC dc, int x1, int y, int x2, COLORREF color);
  void FillCut(HDC dc, const RECT& rect, COLORREF fill, int cut,
               COLORREF border = CLR_NONE);
  void DrawFocus(HDC dc, const RECT& rect);
  void DrawCheck(HDC dc, const RECT& rect, bool checked);
  void DrawHatch(HDC dc, const RECT& rect);
  void DrawContours(HDC dc, const RECT& rect, COLORREF color,
                    int corner, int count);
  void DrawButton(const DRAWITEMSTRUCT* item);
  void DrawListItem(const DRAWITEMSTRUCT* item);
  void DrawEmptyList(HDC dc, const RECT& frame);
  HFONT FontFor(HFONT font) const;
  int EffectiveFontPoint() const;
  const ColorSchemeInfo* FindScheme(const std::string& id) const;

  HWND dialog_ = nullptr;
  HWND owner_ = nullptr;
  ManagementCenterCallbacks callbacks_;
  std::vector<BYTE> template_;
  SettingsPage page_;
  bool install_picker_ = false;
  std::vector<std::string>* install_selection_ = nullptr;
  std::map<int, HWND> controls_;
  std::map<int, SettingsPage> control_page_;
  std::map<int, bool> hot_;
  std::map<int, bool> checked_;
  std::map<int, ULONGLONG> hover_start_;

  int dpi_ = 96;
  double scale_ = 1.0;
  Palette palette_;
  HFONT font_ui_ = nullptr;
  HFONT font_ui_bold_ = nullptr;
  HFONT font_small_ = nullptr;
  HFONT font_heading_ = nullptr;
  HFONT font_title_ = nullptr;
  HFONT font_eyebrow_ = nullptr;
  HFONT font_num_ = nullptr;
  HFONT font_num_big_ = nullptr;
  HFONT font_nav_cn_ = nullptr;
  HFONT font_nav_en_ = nullptr;
  HFONT font_tiny_ = nullptr;
  HBRUSH brush_paper_ = nullptr;
  HBRUSH brush_panel_ = nullptr;
  HBRUSH brush_chip_ = nullptr;
  HBRUSH brush_nav_ = nullptr;
  HANDLE font_resource_ = nullptr;
  std::wstring saira_face_ = L"Bahnschrift";

  std::unique_ptr<UIStyleSettings> style_settings_;
  std::vector<ColorSchemeInfo> schemes_;
  std::string light_scheme_;
  std::string dark_scheme_;
  bool scheme_target_dark_ = false;
  weasel::UIStyle light_style_;
  weasel::UIStyle dark_style_;

  weasel::EndfieldAppearance appearance_;
  std::wstring candidate_font_label_;
  bool dirty_ = false;
  bool busy_ = false;
  bool ready_ = false;
  int forced_theme_ = 0;  // 0 system, 1 light, 2 dark

  std::unique_ptr<weasel::UI> preview_;
  RECT preview_host_{};

  std::vector<SchemaItem> schemas_;
  std::vector<DictionaryItem> dictionaries_;
  std::wstring snapshot_dir_;
  std::vector<BackupFileItem> backup_files_;
  std::vector<BackupManifestItem> manifest_items_;
  std::filesystem::path manifest_path_;
  bool restore_mode_ = false;

  RECT client_{};
  RECT nav_{};
  RECT content_{};
  RECT header_{};
  RECT footer_{};
  RECT list_frame_{};
  RECT detail_rule_{};
  RECT preview_frame_{};
  RECT section_rects_[3]{};

  std::wstring status_;
  std::wstring preview_note_;
  bool status_error_ = false;
  bool schemas_loaded_ = false;
  bool dictionaries_loaded_ = false;
  bool backup_loaded_ = false;
};

// ---------------------------------------------------------------------------
// Window lifecycle

void SettingsWindow::Init() {
  const HWND parent = GetParent(dialog_);
  if (GetWindowLongPtrW(dialog_, GWL_STYLE) & WS_MINIMIZEBOX)
    SetWindowLongPtrW(dialog_, GWL_STYLE,
                      GetWindowLongPtrW(dialog_, GWL_STYLE) & ~WS_MINIMIZEBOX);

  dpi_ = WindowDpi(dialog_);

  const wchar_t* forced = _wgetenv(L"ENDFIELD_SETTINGS_THEME");
  if (forced && _wcsicmp(forced, L"light") == 0)
    forced_theme_ = 1;
  else if (forced && _wcsicmp(forced, L"dark") == 0)
    forced_theme_ = 2;

  if (!install_picker_) {
    const wchar_t* forced_page = _wgetenv(L"ENDFIELD_SETTINGS_PAGE");
    if (forced_page) {
      if (_wcsicmp(forced_page, L"schemas") == 0)
        page_ = SettingsPage::Schemas;
      else if (_wcsicmp(forced_page, L"dictionary") == 0)
        page_ = SettingsPage::Dictionary;
      else if (_wcsicmp(forced_page, L"backup") == 0)
        page_ = SettingsPage::Backup;
      else if (_wcsicmp(forced_page, L"advanced") == 0)
        page_ = SettingsPage::Advanced;
      else if (_wcsicmp(forced_page, L"personalization") == 0)
        page_ = SettingsPage::Personalization;
      else if (_wcsicmp(forced_page, L"appearance") == 0)
        page_ = SettingsPage::Appearance;
    }
  }

  LoadSaira();
  LoadAppearance();
  if (!install_picker_)
    LoadStyleSettings();
  InitPalette();
  CenterWindow(dialog_, owner_);
  UpdateLayoutScale();
  CreateFonts();
  RecreateBrushes();
  CreateControls();
  if (!install_picker_) {
    SyncAppearanceControls();
    PopulateSchemes();
    UpdateSchemeSelection();
  }
  ApplyWindowTheme();
  ApplyListTheme();
  Layout();
  SetWindowTextW(dialog_, Title());
  const auto module = GetModuleHandleW(nullptr);
  SendMessageW(dialog_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(
      LoadImageW(module, MAKEINTRESOURCEW(IDI_DEPLOY), IMAGE_ICON,
                 GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED)));
  SendMessageW(dialog_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(
      LoadImageW(module, MAKEINTRESOURCEW(IDI_DEPLOY), IMAGE_ICON,
                 GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED)));

  if (!install_picker_) {
    preview_ = std::make_unique<weasel::UI>();
  }
  if (preview_ && !preview_->Create(dialog_, true)) {
    preview_.reset();
  } else if (preview_) {
    auto& context = preview_->ctx();
    context.preedit = weasel::Text(L"endfield");
    context.preedit.attributes.emplace_back(0, 8, weasel::HIGHLIGHTED);
    context.cinfo.currentPage = 0;
    context.cinfo.totalPages = 2;
    context.cinfo.is_last_page = false;
    context.cinfo.highlighted = 0;
    context.cinfo.labels = {weasel::Text(L"1"), weasel::Text(L"2"),
                            weasel::Text(L"3"), weasel::Text(L"4")};
    context.cinfo.candies = {weasel::Text(L"终末地"), weasel::Text(L"候选"),
                             weasel::Text(L"界面"), weasel::Text(L"设计")};
    context.cinfo.comments = {weasel::Text(L"Endfield"),
                              weasel::Text(L"hòu xuǎn"),
                              weasel::Text(L"jiè miàn"),
                              weasel::Text(L"shè jì")};
    auto& status = preview_->status();
    status.composing = true;
    status.schema_name = L"输入预览";
    status.schema_id = L"endfield_settings_preview";
    preview_->style().client_caps |= weasel::INLINE_PREEDIT_CAPABLE;
  }

  ready_ = true;
  UpdateNavChecks();
  UpdateControlState();
  ShowForPage();
  SwitchPage(page_);
  SetFocusForPage();
  PostMessageW(dialog_, kActivateSettings, 0, 0);
}

void SettingsWindow::OnDestroy() {
  preview_.reset();
  if (font_resource_) {
    RemoveFontMemResourceEx(font_resource_);
    font_resource_ = nullptr;
  }
}

void SettingsWindow::LoadSaira() {
  const HRSRC resource = FindResourceW(
      GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDR_SAIRA_FONT), RT_RCDATA);
  if (!resource)
    return;
  const DWORD size = SizeofResource(nullptr, resource);
  const HGLOBAL loaded = LoadResource(nullptr, resource);
  void* data = loaded ? LockResource(loaded) : nullptr;
  if (!data || !size)
    return;
  DWORD count = 0;
  font_resource_ = AddFontMemResourceEx(data, size, nullptr, &count);
  if (font_resource_ && count)
    saira_face_ = L"Saira";
}

void SettingsWindow::CreateFonts() {
  DestroyFonts();
  const auto font = [this](int px, int weight, const wchar_t* face) {
    return CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
  };
  font_ui_ = font(14, FW_NORMAL, L"Microsoft YaHei");
  font_ui_bold_ = font(15, FW_SEMIBOLD, L"Microsoft YaHei");
  font_small_ = font(12, FW_NORMAL, L"Microsoft YaHei");
  font_heading_ = font(22, FW_BOLD, L"Microsoft YaHei");
  font_title_ = font(30, FW_BOLD, L"Microsoft YaHei");
  font_eyebrow_ = font(11, FW_SEMIBOLD, saira_face_.c_str());
  font_num_ = font(13, FW_NORMAL, saira_face_.c_str());
  font_num_big_ = font(24, FW_BOLD, saira_face_.c_str());
  font_nav_cn_ = font(17, FW_BOLD, L"Microsoft YaHei");
  font_nav_en_ = font(10, FW_SEMIBOLD, saira_face_.c_str());
  font_tiny_ = font(10, FW_NORMAL, L"Microsoft YaHei");
  for (const auto& item : controls_)
    SendMessageW(item.second, WM_SETFONT,
                 reinterpret_cast<WPARAM>(item.first == kFontPoint ||
                                                  item.first == kSchemaDesc ||
                                                  item.first == kSchemaHotkeys
                                              ? font_ui_
                                              : font_ui_),
                 TRUE);
}

void SettingsWindow::DestroyFonts() {
  for (HFONT* font : {&font_ui_, &font_ui_bold_, &font_small_, &font_heading_,
                      &font_title_, &font_eyebrow_, &font_num_,
                      &font_num_big_, &font_nav_cn_, &font_nav_en_,
                      &font_tiny_}) {
    if (*font)
      DeleteObject(*font);
    *font = nullptr;
  }
}

void SettingsWindow::InitPalette() {
  const bool system_dark = SystemDarkMode();
  bool dark = system_dark;
  if (forced_theme_ == 1)
    dark = false;
  else if (forced_theme_ == 2)
    dark = true;
  else if (appearance_.theme == 1)
    dark = appearance_.color_mode == 2 ||
           (appearance_.color_mode == 0 && system_dark);
  palette_ = Palette{};
  palette_.dark = dark;
  palette_.high_contrast = weasel::EndfieldHighContrast();
  if (palette_.high_contrast) {
    palette_.paper = GetSysColor(COLOR_WINDOW);
    palette_.panel = GetSysColor(COLOR_WINDOW);
    palette_.ink = GetSysColor(COLOR_WINDOWTEXT);
    palette_.ink2 = GetSysColor(COLOR_GRAYTEXT);
    palette_.rule = GetSysColor(COLOR_BTNSHADOW);
    palette_.chip = GetSysColor(COLOR_BTNFACE);
    palette_.signal = GetSysColor(COLOR_HIGHLIGHT);
    palette_.onSignal = GetSysColor(COLOR_HIGHLIGHTTEXT);
    palette_.trace = GetSysColor(COLOR_WINDOWTEXT);
    palette_.danger = GetSysColor(COLOR_WINDOWTEXT);
    palette_.nav = GetSysColor(COLOR_BTNFACE);
    palette_.navText = GetSysColor(COLOR_BTNTEXT);
    palette_.navMuted = GetSysColor(COLOR_GRAYTEXT);
    palette_.navHover = GetSysColor(COLOR_BTNHIGHLIGHT);
    return;
  }
  if (!dark)
    return;
  palette_.paper = RGB(0x19, 0x19, 0x19);
  palette_.panel = RGB(0x22, 0x22, 0x22);
  palette_.ink = RGB(0xed, 0xed, 0xed);
  palette_.ink2 = RGB(0xa3, 0xa3, 0xa3);
  palette_.rule = RGB(0x35, 0x35, 0x35);
  palette_.chip = RGB(0x2e, 0x2e, 0x2e);
  palette_.trace = RGB(0xff, 0xfa, 0x00);
  palette_.navHover = RGB(0x28, 0x28, 0x25);
}

void SettingsWindow::RecreateBrushes() {
  DestroyBrushes();
  brush_paper_ = CreateSolidBrush(palette_.paper);
  brush_panel_ = CreateSolidBrush(palette_.panel);
  brush_chip_ = CreateSolidBrush(palette_.chip);
  brush_nav_ = CreateSolidBrush(palette_.nav);
}

void SettingsWindow::DestroyBrushes() {
  for (HBRUSH* brush : {&brush_paper_, &brush_panel_, &brush_chip_,
                        &brush_nav_}) {
    if (*brush)
      DeleteObject(*brush);
    *brush = nullptr;
  }
}

void SettingsWindow::ApplyWindowTheme() {
  const bool dark = palette_.dark && !palette_.high_contrast;
  using SetAttribute = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
  HMODULE module = GetModuleHandleW(L"dwmapi.dll");
  if (!module)
    module = LoadLibraryW(L"dwmapi.dll");
  if (!module)
    return;
  auto set_attribute = reinterpret_cast<SetAttribute>(
      GetProcAddress(module, "DwmSetWindowAttribute"));
  if (!set_attribute)
    return;
  BOOL enabled = dark ? TRUE : FALSE;
  if (FAILED(set_attribute(dialog_, 20, &enabled, sizeof(enabled))))
    set_attribute(dialog_, 19, &enabled, sizeof(enabled));
}

void SettingsWindow::ApplyListTheme() {
  const wchar_t* theme = palette_.dark ? L"DarkMode_Explorer" : L"Explorer";
  for (const int id : {kSchemeList, kSchemaList, kDictList, kBackupList}) {
    auto it = controls_.find(id);
    if (it != controls_.end())
      SetWindowTheme(it->second, theme, nullptr);
  }
  for (const int id : {kSchemaDesc, kSchemaHotkeys, kFontPoint}) {
    auto it = controls_.find(id);
    if (it != controls_.end())
      SetWindowTheme(it->second, palette_.dark ? L"DarkMode_Explorer" : L"Explorer",
                     nullptr);
  }
}

// ---------------------------------------------------------------------------
// Control construction and layout

HWND SettingsWindow::AddButton(int id, SettingsPage page,
                               const wchar_t* text) {
  HWND button = CreateWindowExW(
      0, L"BUTTON", text,
      WS_CHILD | WS_TABSTOP | BS_OWNERDRAW | BS_CHECKBOX | WS_CLIPSIBLINGS,
      0, 0, 0, 0,
      dialog_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
      GetModuleHandleW(nullptr), nullptr);
  SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
  controls_[id] = button;
  control_page_[id] = page;
  SetWindowSubclass(button, ButtonSubclass, static_cast<UINT_PTR>(id),
                    reinterpret_cast<DWORD_PTR>(this));
  return button;
}

HWND SettingsWindow::AddList(int id, SettingsPage page, bool multi_select) {
  DWORD style = WS_CHILD | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY |
                LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT |
                LBS_HASSTRINGS | WS_CLIPSIBLINGS;
  if (multi_select)
    style |= LBS_MULTIPLESEL;
  HWND list = CreateWindowExW(
      0, L"LISTBOX", L"", style, 0, 0, 0, 0, dialog_,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
      GetModuleHandleW(nullptr), nullptr);
  SendMessageW(list, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
  SendMessageW(list, LB_SETITEMHEIGHT, 0, S(32));
  if (id == kSchemaList)
    SetWindowSubclass(list, ListSubclass, static_cast<UINT_PTR>(id),
                      reinterpret_cast<DWORD_PTR>(this));
  controls_[id] = list;
  control_page_[id] = page;
  return list;
}

HWND SettingsWindow::AddEdit(int id, SettingsPage page, DWORD style) {
  HWND edit = CreateWindowExW(
      0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | style | WS_CLIPSIBLINGS, 0, 0,
      0, 0, dialog_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
      GetModuleHandleW(nullptr), nullptr);
  SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
  controls_[id] = edit;
  control_page_[id] = page;
  return edit;
}

void SettingsWindow::CreateControls() {
  if (install_picker_) {
    // The install picker is deliberately narrow: scheme list, one detail
    // reader, install, and skip. No navigation, appearance controls, or
    // classic preference dialogs.
    AddList(kSchemaList, SettingsPage::Schemas, false);
    AddEdit(kSchemaDesc, SettingsPage::Schemas,
            ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL);
    AddButton(kSchemaApply, SettingsPage::Schemas, L"安装所选方案");
    AddButton(IDCANCEL, static_cast<SettingsPage>(kAlways),
              L"跳过方案选择");
    UpdateControlState();
    return;
  }
  for (int i = 0; i <= kNavLast - kNavFirst; ++i)
    AddButton(kNavFirst + i, static_cast<SettingsPage>(kAlways), kNavs[i].chinese);
  AddButton(IDCANCEL, static_cast<SettingsPage>(kAlways), L"关闭");

  AddButton(kThemeEndfield, SettingsPage::Appearance, L"终末地");
  AddButton(kThemeClassic, SettingsPage::Appearance, L"经典");
  AddButton(kColorSystem, SettingsPage::Appearance, L"跟随系统");
  AddButton(kColorLight, SettingsPage::Appearance, L"浅色");
  AddButton(kColorDark, SettingsPage::Appearance, L"深色");
  AddButton(kSchemeTargetLight, SettingsPage::Appearance, L"浅色配色");
  AddButton(kSchemeTargetDark, SettingsPage::Appearance, L"深色配色");
  AddList(kSchemeList, SettingsPage::Appearance, false);
  AddButton(kLayoutInherit, SettingsPage::Appearance, L"继承");
  AddButton(kLayoutVertical, SettingsPage::Appearance, L"纵向");
  AddButton(kLayoutHorizontal, SettingsPage::Appearance, L"横向");
  AddButton(kLayoutVerticalText, SettingsPage::Appearance, L"竖排");
  AddButton(kFullscreen, SettingsPage::Appearance, L"全屏候选");
  AddButton(kInheritFont, SettingsPage::Appearance, L"继承方案字号");
  AddEdit(kFontPoint, SettingsPage::Appearance,
          ES_NUMBER | ES_AUTOHSCROLL | ES_CENTER);
  AddButton(kLargeFont, SettingsPage::Appearance, L"大字 24 pt");
  AddButton(kContours, SettingsPage::Appearance, L"显示角落等高线");
  AddButton(kMotionOff, SettingsPage::Appearance, L"关闭");
  AddButton(kMotionLight, SettingsPage::Appearance, L"轻量");
  AddButton(kMotionFull, SettingsPage::Appearance, L"完整");
  AddButton(kSaveAppearance, SettingsPage::Appearance, L"保存外观");
  AddButton(kResetAppearance, SettingsPage::Appearance, L"恢复默认");
  AddButton(kReplayPreview, SettingsPage::Appearance, L"重播动画");

  AddList(kSchemaList, SettingsPage::Schemas, false);
  AddEdit(kSchemaDesc, SettingsPage::Schemas,
          ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL);
  AddEdit(kSchemaHotkeys, SettingsPage::Schemas, ES_READONLY | ES_AUTOHSCROLL);
  AddButton(kSchemaToggle, SettingsPage::Schemas, L"启用 / 停用");
  AddButton(kImportFolder, SettingsPage::Schemas, L"导入方案文件夹");
  AddButton(kImportPackage, SettingsPage::Schemas, L"导入压缩包");
  AddButton(kImportFile, SettingsPage::Schemas, L"导入单个 YAML");
  AddButton(kSchemaRefresh, SettingsPage::Schemas, L"刷新");
  AddButton(kSchemaApply, SettingsPage::Schemas, L"应用方案");

  AddList(kDictList, SettingsPage::Dictionary, false);
  AddButton(kDictBackup, SettingsPage::Dictionary, L"备份快照");
  AddButton(kDictRestore, SettingsPage::Dictionary, L"恢复快照");
  AddButton(kDictExport, SettingsPage::Dictionary, L"导出词条");
  AddButton(kDictImport, SettingsPage::Dictionary, L"导入词条");
  AddButton(kDictRefresh, SettingsPage::Dictionary, L"刷新");

  AddList(kBackupList, SettingsPage::Backup, true);
  AddButton(kBackupAll, SettingsPage::Backup, L"全选");
  AddButton(kBackupNone, SettingsPage::Backup, L"全不选");
  AddButton(kBackupRefresh, SettingsPage::Backup, L"刷新");
  AddButton(kBackupCreate, SettingsPage::Backup, L"创建备份…");
  AddButton(kBackupPick, SettingsPage::Backup, L"读取备份清单…");
  AddButton(kBackupRestore, SettingsPage::Backup, L"开始恢复所选");
  AddButton(kBackupCancel, SettingsPage::Backup, L"返回文件列表");

  AddButton(kClassicSettings, SettingsPage::Advanced, L"打开经典设置");
  AddButton(kOpenDataFolder, SettingsPage::Advanced, L"打开用户数据目录");
  AddButton(kFontLicense, SettingsPage::Advanced, L"查看 Saira 字体许可");
  AddButton(kChangeDataFolder, SettingsPage::Advanced, L"更改方案数据目录…");

  const auto personalization = SettingsPage::Personalization;
  AddButton(kInlinePreedit, personalization, L"在文本框中显示输入编码");
  AddButton(kTextHighlight, personalization, L"仅用文字颜色标记当前候选");
  AddButton(kHighlightColor, personalization, L"浅色模式选中颜色…");
  AddButton(kHighlightColorDark, personalization, L"深色模式选中颜色…");
  AddEdit(kCandidateCount, personalization, ES_NUMBER | ES_AUTOHSCROLL);
  SendMessageW(controls_[kCandidateCount], EM_SETLIMITTEXT, 1, 0);
  AddEdit(kCandidateSpacing, personalization, ES_NUMBER | ES_AUTOHSCROLL);
  SendMessageW(controls_[kCandidateSpacing], EM_SETLIMITTEXT, 2, 0);
  AddButton(kInputStats, personalization, L"记录输入统计");
  AddButton(kImportCandidateFont, personalization, L"导入并使用字体…");
  AddButton(kResetCandidateFont, personalization, L"恢复方案字体");
  AddButton(kSavePersonalization, personalization, L"保存设置");

  UpdateControlState();
}

void SettingsWindow::Place(int id, const RECT& rect) {
  auto it = controls_.find(id);
  if (it == controls_.end())
    return;
  SetWindowPos(it->second, nullptr, rect.left, rect.top, rect.right - rect.left,
               rect.bottom - rect.top,
               SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void SettingsWindow::Layout() {
  if (!dialog_)
    return;
  GetClientRect(dialog_, &client_);
  if (install_picker_) {
    content_ = {0, 0, client_.right, client_.bottom};
    header_ = {S(40), S(12), content_.right - S(40), S(80)};
    footer_ = {S(40), content_.bottom - S(84), content_.right - S(40),
               content_.bottom};
    nav_ = {};
    LayoutInstallPicker(content_);
    return;
  }
  const int nav_width = S(kNavWidth);
  nav_ = {0, 0, nav_width, client_.bottom};
  content_ = {nav_width, 0, client_.right, client_.bottom};
  header_ = {content_.left + S(36), S(12),
             content_.right - S(36), S(80)};
  footer_ = {content_.left + S(36), client_.bottom - S(70),
             content_.right - S(36), client_.bottom};

  const int left = content_.left + S(36);
  const int right = content_.right - S(36);
  const int width = right - left;
  const int top = S(96);
  const int footer_line = footer_.top;
  const int page_bottom = footer_line - S(12);
  const int gap = S(8);
  const int small_h = S(32);
  const int button_h = S(34);
  const int primary_w = S(142);

  for (int i = 0; i <= kNavLast - kNavFirst; ++i) {
    const int y = S(126) + i * (S(64) + S(8));
    Place(kNavFirst + i, {S(12), y, nav_.right - S(12), y + S(64)});
  }

  if (page_ == SettingsPage::Appearance) {
    const int left_w = S(440);
    const int right_x = left + left_w + S(28);
    const int right_w = right - right_x;
    const int half = (left_w - gap) / 2;
    const int third = (left_w - gap * 2) / 3;
    const int quarter = (left_w - gap * 3) / 4;

    Place(kThemeEndfield, {left, S(132), left + half, S(166)});
    Place(kThemeClassic,
          {left + half + gap, S(132), left + left_w, S(166)});
    Place(kColorSystem, {left, S(196), left + third, S(228)});
    Place(kColorLight,
          {left + third + gap, S(196), left + third * 2 + gap,
           S(228)});
    Place(kColorDark,
          {left + (third + gap) * 2, S(196), left + left_w, S(228)});
    Place(kLayoutInherit, {left, S(282), left + quarter, S(316)});
    Place(kLayoutVertical,
          {left + quarter + gap, S(282), left + quarter * 2 + gap,
           S(316)});
    Place(kLayoutHorizontal,
          {left + (quarter + gap) * 2, S(282),
           left + quarter * 3 + gap * 2, S(316)});
    Place(kLayoutVerticalText,
          {left + (quarter + gap) * 3, S(282), left + left_w,
           S(316)});
    Place(kFullscreen, {left, S(324), left + S(150),
                        S(350)});
    Place(kInheritFont, {left, S(370), left + S(150),
                         S(398)});
    Place(kFontPoint, {left + S(158), S(370),
                       left + S(214), S(398)});
    Place(kLargeFont, {left + S(224), S(370),
                       left + S(330), S(398)});
    Place(kContours, {left, S(404), left + S(240),
                      S(430)});
    Place(kMotionOff, {left, S(486), left + third, S(520)});
    Place(kMotionLight,
          {left + third + gap, S(486), left + third * 2 + gap,
           S(520)});
    Place(kMotionFull,
          {left + (third + gap) * 2, S(486), left + left_w,
           S(520)});
    Place(kResetAppearance,
          {left, page_bottom - button_h, left + S(112), page_bottom});
    Place(kSaveAppearance,
          {left + left_w - primary_w, page_bottom - button_h, left + left_w,
           page_bottom});

    Place(kReplayPreview, {right - S(104), S(104), right, S(132)});
    preview_frame_ = {right_x, S(138), right, S(344)};
    preview_host_ = {preview_frame_.left + S(1),
                     preview_frame_.top + S(1),
                     preview_frame_.right - S(1),
                     preview_frame_.bottom - S(1)};
    const int scheme_half = (right_w - gap) / 2;
    Place(kSchemeTargetLight,
          {right_x, S(394), right_x + scheme_half, S(424)});
    Place(kSchemeTargetDark,
          {right_x + scheme_half + gap, S(394), right, S(424)});
    Place(kSchemeList, {right_x, S(430), right, S(590)});
  } else if (page_ == SettingsPage::Schemas) {
    const int list_w = S(500);
    list_frame_ = {left, top, left + list_w, page_bottom - S(46)};
    Place(kSchemaList,
          {list_frame_.left + 1, list_frame_.top + 1, list_frame_.right - 1,
           list_frame_.bottom - 1});
    const int detail_x = list_frame_.right + S(28);
    detail_rule_ = {detail_x - S(14), top, detail_x - S(13),
                    page_bottom - S(46)};
    Place(kSchemaDesc, {detail_x, S(190), right, S(410)});
    Place(kSchemaHotkeys, {detail_x, S(440), right, S(468)});
    Place(kSchemaToggle, {left, page_bottom - button_h, left + S(110),
                          page_bottom});
    Place(kImportFolder,
          {left + S(118), page_bottom - button_h,
           left + S(260), page_bottom});
    Place(kImportPackage,
          {left + S(268), page_bottom - button_h,
           left + S(384), page_bottom});
    Place(kImportFile,
          {left + S(392), page_bottom - button_h,
           left + S(500), page_bottom});
    // Refresh sits beside the primary action in the detail column: the
    // toolbar row under the list is already full once the archive entry
    // joins the three import actions.
    Place(kSchemaRefresh,
          {right - primary_w - S(86), page_bottom - button_h,
           right - primary_w - S(10), page_bottom});
    Place(kSchemaApply,
          {right - primary_w, page_bottom - button_h, right, page_bottom});
  } else if (page_ == SettingsPage::Dictionary) {
    const int list_w = S(500);
    list_frame_ = {left, top, left + list_w, page_bottom - S(46)};
    Place(kDictList,
          {list_frame_.left + 1, list_frame_.top + 1, list_frame_.right - 1,
           list_frame_.bottom - 1});
    const int detail_x = list_frame_.right + S(28);
    detail_rule_ = {detail_x - S(14), top, detail_x - S(13),
                    page_bottom - S(46)};
    int y = S(200);
    const int action_w = right - detail_x;
    for (int id : {kDictBackup, kDictRestore, kDictExport, kDictImport}) {
      Place(id, {detail_x, y, detail_x + action_w, y + button_h});
      y += button_h + S(10);
    }
    Place(kDictRefresh, {left, page_bottom - button_h, left + S(100),
                         page_bottom});
  } else if (page_ == SettingsPage::Backup) {
    const int list_w = S(560);
    list_frame_ = {left, top, left + list_w, page_bottom - S(56)};
    Place(kBackupList,
          {list_frame_.left + 1, list_frame_.top + 1, list_frame_.right - 1,
           list_frame_.bottom - 1});
    const int detail_x = list_frame_.right + S(28);
    detail_rule_ = {detail_x - S(14), top, detail_x - S(13),
                    list_frame_.bottom};
    const int action_w = right - detail_x;
    const int y = S(286);
    Place(kBackupCreate, {detail_x, y, right, y + button_h});
    Place(kBackupRestore, {detail_x, y, right, y + button_h});
    Place(kBackupPick, {detail_x, y + button_h + S(10), right, y + button_h * 2 + S(10)});
    Place(kBackupCancel, {detail_x, y + button_h + S(10), right, y + button_h * 2 + S(10)});
    Place(kBackupAll, {left, page_bottom - button_h, left + S(86),
                       page_bottom});
    Place(kBackupNone,
          {left + S(94), page_bottom - button_h, left + S(190),
           page_bottom});
    Place(kBackupRefresh,
          {left + S(198), page_bottom - button_h, left + S(288),
           page_bottom});
  } else if (page_ == SettingsPage::Advanced) {
    Place(kClassicSettings, {left, S(224), left + S(210), S(258)});
    Place(kOpenDataFolder, {left, S(268), left + S(210), S(302)});
    Place(kChangeDataFolder, {left + S(222), S(268), left + S(432), S(302)});
    Place(kFontLicense, {left, S(312), left + S(240), S(346)});
  } else if (page_ == SettingsPage::Personalization) {
    const int controls_right = left + width * 55 / 100;
    preview_frame_ = {controls_right + S(20), S(156), right, S(386)};
    preview_host_ = {preview_frame_.left + S(1), preview_frame_.top + S(1),
                     preview_frame_.right - S(1), preview_frame_.bottom - S(1)};
    Place(kInlinePreedit, {left, S(139), controls_right, S(172)});
    Place(kTextHighlight, {left, S(245), controls_right, S(278)});
    Place(kHighlightColor, {left, S(285), left + S(162), S(319)});
    Place(kHighlightColorDark,
          {left + S(174), S(285), left + S(336), S(319)});
    Place(kCandidateCount, {left + S(138), S(340), left + S(188), S(372)});
    Place(kCandidateSpacing, {left + S(138), S(378), left + S(188), S(410)});
    // Sits next to the save button: the switch is persisted with the draft and
    // applied by the same maintenance pass as the rest of the appearance.
    Place(kInputStats,
          {left, page_bottom - button_h, left + S(300), page_bottom});
    Place(kImportCandidateFont, {left, S(498), left + S(183), S(532)});
    Place(kResetCandidateFont, {left + S(193), S(498), left + S(342), S(532)});
    Place(kSavePersonalization,
          {right - primary_w, page_bottom - button_h, right, page_bottom});
  }

  auto close = controls_.find(IDCANCEL);
  if (close != controls_.end())
    Place(IDCANCEL, {right - S(96), footer_.top + S(6), right,
                     footer_.top + S(36)});

  ShowForPage();
  InvalidateRect(dialog_, nullptr, FALSE);
  if (page_ == SettingsPage::Appearance)
    UpdateControlState();
  PositionPreview();
}

void SettingsWindow::LayoutInstallPicker(const RECT& content) {
  const int left = S(40);
  const int right = content.right - S(40);
  const int page_bottom = footer_.top - S(16);
  const int button_h = S(34);
  const int primary_w = S(168);
  const int secondary_w = S(150);
  const int list_w = (std::max)(S(360), (right - left) * 55 / 100);

  list_frame_ = {left, S(152), left + list_w, page_bottom - S(54)};
  Place(kSchemaList,
        {list_frame_.left + 1, list_frame_.top + 1, list_frame_.right - 1,
         list_frame_.bottom - 1});

  const int detail_x = list_frame_.right + S(28);
  Place(kSchemaDesc, {detail_x, S(314), right, S(470)});
  Place(kSchemaApply,
        {right - primary_w, page_bottom - button_h, right, page_bottom});
  Place(IDCANCEL,
        {right - primary_w - S(12) - secondary_w, page_bottom - button_h,
         right - primary_w - S(12), page_bottom});

  ShowForPage();
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::ShowForPage() {
  for (const auto& item : controls_) {
    const auto page = control_page_.find(item.first);
    const bool always = page == control_page_.end() ||
                        static_cast<int>(page->second) == kAlways;
    bool visible = always || page->second == page_;
    if (item.first == kBackupCreate || item.first == kBackupPick)
      visible = visible && !restore_mode_;
    if (item.first == kBackupRestore || item.first == kBackupCancel)
      visible = visible && restore_mode_;
    if (item.first == kSchemaList && schemas_.empty())
      visible = false;
    if (item.first == kDictList && dictionaries_.empty())
      visible = false;
    if (item.first == kSchemeList && schemes_.empty())
      visible = false;
    if (item.first == kBackupList && (restore_mode_ ? manifest_items_.empty() : backup_files_.empty()))
      visible = false;
    if ((item.first == kSchemaDesc || item.first == kSchemaHotkeys) && schemas_.empty())
      visible = false;
    ShowWindow(item.second, visible ? SW_SHOW : SW_HIDE);
  }
}

void SettingsWindow::OnSize() {
  if (!dialog_ || !ready_)
    return;
  const double before = scale_;
  UpdateLayoutScale();
  if (std::fabs(before - scale_) > 0.005) {
    CreateFonts();
    RecreateBrushes();
  }
  Layout();
}

void SettingsWindow::SwitchPage(SettingsPage page) {
  if (page < SettingsPage::Appearance || page > SettingsPage::Personalization)
    return;
  page_ = page;
  if (page == SettingsPage::Schemas && !schemas_loaded_)
    ReloadSchemas();
  if (page == SettingsPage::Dictionary && !dictionaries_loaded_)
    ReloadDictionaries();
  if (page == SettingsPage::Backup && !backup_loaded_)
    ReloadBackupFiles();
  UpdateNavChecks();
  status_.clear();
  status_error_ = false;
  ShowForPage();
  Layout();
  SetDefaultButton();
  SetFocusForPage();
  if (page == SettingsPage::Appearance || page == SettingsPage::Personalization)
    UpdatePreview();
  else if (preview_)
    preview_->Hide();
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::UpdateNavChecks() {
  for (int i = 0; i <= kNavLast - kNavFirst; ++i) {
    auto it = controls_.find(kNavFirst + i);
    if (it == controls_.end())
      continue;
    SendMessageW(it->second, BM_SETCHECK,
                 static_cast<WPARAM>(static_cast<int>(page_) == i ? BST_CHECKED
                                                                  : BST_UNCHECKED),
                 0);
  }
}

void SettingsWindow::UpdateControlState() {
  if (!controls_.count(kInheritFont) || !controls_.count(kFullscreen))
    return;
  const bool endfield = appearance_.theme == 1;
  const bool can_read_style = style_settings_ != nullptr;
  for (int id : {kColorSystem, kColorLight, kColorDark, kLayoutInherit,
                 kLayoutVertical, kLayoutHorizontal, kLayoutVerticalText,
                 kFullscreen, kInheritFont, kFontPoint, kLargeFont, kContours,
                 kMotionOff, kMotionLight, kMotionFull, kSaveAppearance}) {
    auto it = controls_.find(id);
    if (it != controls_.end())
      EnableWindow(it->second, endfield || id == kSaveAppearance);
  }
  auto scheme = controls_.find(kSchemeList);
  if (scheme != controls_.end())
    EnableWindow(scheme->second, can_read_style);
  const bool inherit =
      SendMessageW(controls_[kInheritFont], BM_GETCHECK, 0, 0) == BST_CHECKED;
  EnableWindow(controls_[kFontPoint], endfield && !inherit);
  const bool concrete =
      SendMessageW(controls_[kLayoutInherit], BM_GETCHECK, 0, 0) != BST_CHECKED;
  EnableWindow(controls_[kFullscreen], endfield && concrete);
  EnableWindow(controls_[kTextHighlight], endfield);
  EnableWindow(controls_[kHighlightColor], endfield &&
                                             appearance_.text_only_highlight);
  EnableWindow(controls_[kHighlightColorDark],
               endfield && appearance_.text_only_highlight);
  EnableWindow(controls_[kResetCandidateFont], !candidate_font_label_.empty());
  EnableWindow(controls_[kChangeDataFolder], !!callbacks_.change_data_directory);
}

void SettingsWindow::SetDefaultButton() {
  if (install_picker_) {
    SendMessageW(dialog_, DM_SETDEFID, static_cast<WPARAM>(kSchemaApply), 0);
    return;
  }
  int id = IDCANCEL;
  switch (page_) {
    case SettingsPage::Appearance:
      id = kSaveAppearance;
      break;
    case SettingsPage::Schemas:
      id = kSchemaApply;
      break;
    case SettingsPage::Backup:
      id = restore_mode_ ? kBackupRestore : kBackupCreate;
      break;
    case SettingsPage::Dictionary:
      id = kDictList;
      break;
    case SettingsPage::Advanced:
      id = kClassicSettings;
      break;
    case SettingsPage::Personalization:
      id = kSavePersonalization;
      break;
  }
  SendMessageW(dialog_, DM_SETDEFID, static_cast<WPARAM>(id), 0);
}

void SettingsWindow::SetFocusForPage() {
  if (install_picker_) {
    if (controls_.count(kSchemaList))
      SetFocus(controls_[kSchemaList]);
    return;
  }
  HWND target = controls_.count(kNavFirst + static_cast<int>(page_))
                    ? controls_[kNavFirst + static_cast<int>(page_)]
                    : nullptr;
  if (page_ == SettingsPage::Appearance && controls_.count(kThemeEndfield))
    target = controls_[kThemeEndfield];
  if (target)
    SetFocus(target);
}

// ---------------------------------------------------------------------------
// Appearance state and preview

void SettingsWindow::LoadAppearance() {
  appearance_ = weasel::LoadEndfieldAppearance();
  appearance_.motion = weasel::NormalizeEndfieldMotion(appearance_.motion);
  if (!install_picker_)
    LoadCandidateFontLabel();
}

void SettingsWindow::SyncAppearanceControls() {
  if (!controls_.count(kThemeEndfield))
    return;
  const auto check = [&](int id, bool checked) {
    SendMessageW(controls_[id], BM_SETCHECK,
                 checked ? BST_CHECKED : BST_UNCHECKED, 0);
  };
  check(kThemeEndfield, appearance_.theme == 1);
  check(kThemeClassic, appearance_.theme == 0);
  check(kColorSystem, appearance_.color_mode == 0);
  check(kColorLight, appearance_.color_mode == 1);
  check(kColorDark, appearance_.color_mode == 2);
  check(kSchemeTargetLight, !scheme_target_dark_);
  check(kSchemeTargetDark, scheme_target_dark_);
  const int layout = appearance_.layout;
  check(kLayoutInherit, layout < 0);
  check(kLayoutVertical, layout >= 0 && layout % 3 == 0);
  check(kLayoutHorizontal, layout >= 0 && layout % 3 == 1);
  check(kLayoutVerticalText, layout >= 0 && layout % 3 == 2);
  check(kFullscreen, layout >= 3);
  check(kInheritFont, appearance_.font_point == 0);
  check(kContours, appearance_.contours);
  check(kInlinePreedit, appearance_.inline_preedit);
  check(kTextHighlight, appearance_.text_only_highlight);
  check(kInputStats, appearance_.input_stats_enabled);
  SetDlgItemInt(dialog_, kCandidateCount, appearance_.candidate_count, FALSE);
  SetDlgItemInt(dialog_, kCandidateSpacing, appearance_.candidate_spacing, FALSE);
  check(kMotionOff, appearance_.motion == 0);
  check(kMotionLight, appearance_.motion == 1);
  check(kMotionFull, appearance_.motion == 2);
  SendMessageW(controls_[kFontPoint], EM_SETLIMITTEXT, 2, 0);
  SetDlgItemInt(dialog_, kFontPoint,
                static_cast<UINT>(appearance_.font_point == 0
                                      ? EffectiveFontPoint()
                                      : appearance_.font_point),
                FALSE);
  UpdateControlState();
}

void SettingsWindow::LoadStyleSettings() {
  auto* levers = rime_get_api()->find_module("levers");
  if (!levers)
    return;
  auto* api = reinterpret_cast<RimeLeversApi*>(levers->get_api());
  if (!api)
    return;
  style_settings_ = std::make_unique<UIStyleSettings>();
  if (!style_settings_->settings() ||
      !api->load_settings(style_settings_->settings())) {
    style_settings_.reset();
    return;
  }
  style_settings_->GetPresetColorSchemes(&schemes_);
  light_scheme_ = style_settings_->GetActiveColorScheme();
  dark_scheme_ = style_settings_->GetDarkColorScheme();
  ReloadBaseStyles();
  PopulateSchemes();
  UpdateSchemeSelection();
}

void SettingsWindow::ReloadBaseStyles() {
  if (!style_settings_)
    return;
  style_settings_->SelectColorScheme(light_scheme_);
  style_settings_->LoadPreviewStyle(&light_style_);
  const std::string dark = dark_scheme_.empty() ? light_scheme_ : dark_scheme_;
  style_settings_->SelectColorScheme(dark);
  style_settings_->LoadPreviewStyle(&dark_style_);
  style_settings_->SelectColorScheme(light_scheme_);
}

void SettingsWindow::PopulateSchemes() {
  auto it = controls_.find(kSchemeList);
  if (it == controls_.end())
    return;
  HWND list = it->second;
  ResetOwnerDrawList(list, S(34));
  for (size_t i = 0; i < schemes_.size(); ++i) {
    const auto name = u8tow(schemes_[i].name.empty() ? schemes_[i].color_scheme_id
                                                     : schemes_[i].name);
    SendMessageW(list, LB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(name.c_str()));
    SendMessageW(list, LB_SETITEMDATA, static_cast<WPARAM>(i),
                 static_cast<LPARAM>(i));
  }
  ShowWindow(list, schemes_.empty() ? SW_HIDE : SW_SHOW);
  UpdateSchemeSelection();
}

void SettingsWindow::UpdateSchemeSelection() {
  auto it = controls_.find(kSchemeList);
  if (it == controls_.end())
    return;
  const auto& active = scheme_target_dark_ ? dark_scheme_ : light_scheme_;
  int selected = -1;
  for (size_t i = 0; i < schemes_.size(); ++i) {
    if (schemes_[i].color_scheme_id == active) {
      selected = static_cast<int>(i);
      break;
    }
  }
  SendMessageW(it->second, LB_SETCURSEL, static_cast<WPARAM>(selected), 0);
  InvalidateRect(it->second, nullptr, FALSE);
}

void SettingsWindow::ReadDraft() {
  if (!controls_.count(kThemeEndfield))
    return;
  appearance_.theme =
      SendMessageW(controls_[kThemeEndfield], BM_GETCHECK, 0, 0) == BST_CHECKED
          ? 1
          : 0;
  if (SendMessageW(controls_[kColorDark], BM_GETCHECK, 0, 0) == BST_CHECKED)
    appearance_.color_mode = 2;
  else if (SendMessageW(controls_[kColorLight], BM_GETCHECK, 0, 0) ==
           BST_CHECKED)
    appearance_.color_mode = 1;
  else
    appearance_.color_mode = 0;

  if (SendMessageW(controls_[kLayoutInherit], BM_GETCHECK, 0, 0) ==
      BST_CHECKED) {
    appearance_.layout = -1;
  } else {
    int base = 0;
    if (SendMessageW(controls_[kLayoutHorizontal], BM_GETCHECK, 0, 0) ==
        BST_CHECKED)
      base = 1;
    else if (SendMessageW(controls_[kLayoutVerticalText], BM_GETCHECK, 0, 0) ==
             BST_CHECKED)
      base = 2;
    const bool fullscreen =
        SendMessageW(controls_[kFullscreen], BM_GETCHECK, 0, 0) == BST_CHECKED;
    appearance_.layout = base + (fullscreen ? 3 : 0);
  }

  const bool inherit =
      SendMessageW(controls_[kInheritFont], BM_GETCHECK, 0, 0) == BST_CHECKED;
  if (inherit) {
    appearance_.font_point = 0;
  } else {
    BOOL translated = FALSE;
    UINT value =
        GetDlgItemInt(dialog_, kFontPoint, &translated, FALSE);
    if (!translated)
      value = static_cast<UINT>(EffectiveFontPoint());
    value = (std::max)(8u, (std::min)(72u, value));
    appearance_.font_point = static_cast<int>(value);
  }
  appearance_.contours =
      SendMessageW(controls_[kContours], BM_GETCHECK, 0, 0) == BST_CHECKED;
  appearance_.inline_preedit =
      SendMessageW(controls_[kInlinePreedit], BM_GETCHECK, 0, 0) == BST_CHECKED;
  appearance_.text_only_highlight =
      SendMessageW(controls_[kTextHighlight], BM_GETCHECK, 0, 0) == BST_CHECKED;
  appearance_.input_stats_enabled =
      SendMessageW(controls_[kInputStats], BM_GETCHECK, 0, 0) == BST_CHECKED;
  BOOL count_valid = FALSE;
  const UINT count = GetDlgItemInt(dialog_, kCandidateCount, &count_valid, FALSE);
  if (count_valid && count <= 9)
    appearance_.candidate_count = static_cast<int>(count);
  BOOL spacing_valid = FALSE;
  const UINT spacing = GetDlgItemInt(dialog_, kCandidateSpacing, &spacing_valid, FALSE);
  if (spacing_valid && spacing <= 40)
    appearance_.candidate_spacing = static_cast<int>(spacing);
  if (SendMessageW(controls_[kMotionOff], BM_GETCHECK, 0, 0) == BST_CHECKED)
    appearance_.motion = 0;
  else if (SendMessageW(controls_[kMotionLight], BM_GETCHECK, 0, 0) ==
           BST_CHECKED)
    appearance_.motion = 1;
  else
    appearance_.motion = 2;
  appearance_.motion = weasel::NormalizeEndfieldMotion(appearance_.motion);
}

void SettingsWindow::ResetDraft() {
  appearance_ = weasel::EndfieldAppearance{};
  if (controls_.empty())
    return;
  SendMessageW(controls_[kThemeEndfield], BM_SETCHECK, BST_CHECKED, 0);
  SendMessageW(controls_[kThemeClassic], BM_SETCHECK, BST_UNCHECKED, 0);
  SendMessageW(controls_[kColorSystem], BM_SETCHECK, BST_UNCHECKED, 0);
  SendMessageW(controls_[kColorLight], BM_SETCHECK, BST_UNCHECKED, 0);
  SendMessageW(controls_[kColorDark], BM_SETCHECK, BST_CHECKED, 0);
  SendMessageW(controls_[kLayoutInherit], BM_SETCHECK, BST_UNCHECKED, 0);
  SendMessageW(controls_[kLayoutVertical], BM_SETCHECK, BST_UNCHECKED, 0);
  SendMessageW(controls_[kLayoutHorizontal], BM_SETCHECK, BST_CHECKED, 0);
  SendMessageW(controls_[kLayoutVerticalText], BM_SETCHECK, BST_UNCHECKED, 0);
  SendMessageW(controls_[kFullscreen], BM_SETCHECK, BST_UNCHECKED, 0);
  SendMessageW(controls_[kInheritFont], BM_SETCHECK, BST_CHECKED, 0);
  SetDlgItemInt(dialog_, kFontPoint,
                static_cast<UINT>(EffectiveFontPoint()), FALSE);
  SendMessageW(controls_[kContours], BM_SETCHECK, BST_CHECKED, 0);
  SendMessageW(controls_[kMotionFull], BM_SETCHECK, BST_CHECKED, 0);
  SendMessageW(controls_[kMotionOff], BM_SETCHECK, BST_UNCHECKED, 0);
  SendMessageW(controls_[kMotionLight], BM_SETCHECK, BST_UNCHECKED, 0);
  SyncAppearanceControls();
  dirty_ = true;
  UpdateControlState();
  UpdatePreview();
  InvalidateRect(dialog_, nullptr, FALSE);
}

int SettingsWindow::EffectiveFontPoint() const {
  const bool dark = palette_.dark;
  const int from_style = dark ? dark_style_.font_point : light_style_.font_point;
  return (std::max)(8, (std::min)(72, from_style > 0 ? from_style : 14));
}

void SettingsWindow::UpdatePreview() {
  if (!preview_)
    return;
  if (page_ != SettingsPage::Appearance &&
      page_ != SettingsPage::Personalization) {
    preview_->Hide();
    return;
  }
  ReadDraft();
  const bool system_dark = SystemDarkMode();
  bool preview_dark = scheme_target_dark_;
  if (forced_theme_ == 1)
    preview_dark = false;
  else if (forced_theme_ == 2)
    preview_dark = true;
  else if (appearance_.theme == 0)
    preview_dark = system_dark;
  else if (!scheme_target_dark_)
    preview_dark = appearance_.color_mode == 2 ||
                   (appearance_.color_mode == 0 && system_dark);

  weasel::UIStyle style = preview_dark ? dark_style_ : light_style_;
  if (style.font_face.empty() || style.font_point <= 0) {
    // An undeployed profile can still preview the bundled configuration.
    RimeConfig config{};
    auto* rime = rime_get_api();
    if (rime->config_open("weasel", &config)) {
      LoadWeaselUIStyle(&config, style, true);
      rime->config_close(&config);
    }
  }
  weasel::endfield::ApplyCandidateFontToStyle(style);
  auto preview_appearance = appearance_;
  preview_appearance.color_mode = preview_dark ? 2 : 1;
  weasel::ApplyEndfieldAppearance(style, preview_appearance, system_dark);
  const bool fullscreen =
      style.layout_type == weasel::UIStyle::LAYOUT_VERTICAL_FULLSCREEN ||
      style.layout_type == weasel::UIStyle::LAYOUT_HORIZONTAL_FULLSCREEN ||
      style.layout_type == weasel::UIStyle::LAYOUT_VERTICAL_TEXT_FULLSCREEN;
  switch (style.layout_type) {
    case weasel::UIStyle::LAYOUT_VERTICAL_FULLSCREEN:
      style.layout_type = weasel::UIStyle::LAYOUT_VERTICAL;
      break;
    case weasel::UIStyle::LAYOUT_HORIZONTAL_FULLSCREEN:
      style.layout_type = weasel::UIStyle::LAYOUT_HORIZONTAL;
      break;
    case weasel::UIStyle::LAYOUT_VERTICAL_TEXT_FULLSCREEN:
      style.layout_type = weasel::UIStyle::LAYOUT_VERTICAL_TEXT;
      break;
    default:
      break;
  }
  style.inline_preedit = appearance_.inline_preedit && !fullscreen;
  weasel::NormalizePanelStyleCaps(style);
  auto& candidates = preview_->ctx().cinfo;
  constexpr const wchar_t* examples[] = {
      L"终末地", L"候选", L"界面", L"设计", L"字体", L"文字", L"输入", L"方案", L"预览"};
  const size_t count = appearance_.candidate_count ? appearance_.candidate_count : 7;
  candidates.candies.clear();
  candidates.labels.clear();
  candidates.comments.clear();
  for (size_t i = 0; i < count; ++i) {
    candidates.candies.emplace_back(examples[i]);
    candidates.labels.emplace_back(std::to_wstring(i + 1));
    candidates.comments.emplace_back(i == 0 ? L"Endfield" : L"");
  }
  // Keep the wider nine-candidate samples readable inside the preview card.
  if (page_ == SettingsPage::Personalization && count > 3 &&
      style.layout_type == weasel::UIStyle::LAYOUT_HORIZONTAL)
    style.layout_type = weasel::UIStyle::LAYOUT_VERTICAL;
  preview_->style() = style;
  preview_->Refresh();
  PositionPreview();
  preview_->Show();
  preview_note_ = fullscreen
                      ? L"全屏布局在预览中按普通候选排版显示，实际使用时铺满屏幕。"
                      : L"";
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::PositionPreview() {
  if (!preview_ || !preview_->hwnd() ||
      (page_ != SettingsPage::Appearance && page_ != SettingsPage::Personalization))
    return;
  const HWND panel = preview_->hwnd();
  POINT origin{preview_host_.left, preview_host_.top};
  ClientToScreen(dialog_, &origin);
  RECT panel_rect{};
  GetWindowRect(panel, &panel_rect);
  const int width = panel_rect.right - panel_rect.left;
  const int height = panel_rect.bottom - panel_rect.top;
  const int host_width = preview_host_.right - preview_host_.left;
  const int host_height = preview_host_.bottom - preview_host_.top;
  const int x = origin.x + (std::max)(0, (host_width - width) / 2);
  const int y = origin.y + (std::max)(0, (host_height - height) / 2);
  SetWindowPos(panel, HWND_TOP, x, y, 0, 0,
               SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  const int visible_width = (std::min)(width, int(origin.x) + host_width - x);
  const int visible_height = (std::min)(height, int(origin.y) + host_height - y);
  if (visible_width == width && visible_height == height) {
    SetWindowRgn(panel, nullptr, TRUE);
  } else if (HRGN clip = CreateRectRgn(0, 0, (std::max)(0, visible_width),
                                      (std::max)(0, visible_height))) {
    if (!SetWindowRgn(panel, clip, TRUE))
      DeleteObject(clip);
  }
}

void SettingsWindow::SaveAppearance() {
  if (!BeginBusy(L"正在保存外观并重启输入服务…"))
    return;
  ReadDraft();
  std::wstring error;
  if (ApplyAppearance(callbacks_, appearance_, light_scheme_, dark_scheme_,
                      &error)) {
    dirty_ = false;
    SetStatus(L"外观已保存并应用。关闭窗口不会撤销本次更改。");
  } else {
    SetStatus(error.empty() ? L"外观未保存。" : error, true);
  }
  EndBusy();
  UpdateThemeAfterDraft();
  UpdatePreview();
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::PickHighlightColor(bool dark) {
  static COLORREF custom[16]{};
  const auto rgb = static_cast<unsigned>(
      dark ? appearance_.highlight_rgb_dark : appearance_.highlight_rgb);
  CHOOSECOLORW chooser{};
  chooser.lStructSize = sizeof(chooser);
  chooser.hwndOwner = dialog_;
  chooser.lpCustColors = custom;
  chooser.rgbResult = RGB(rgb >> 16, rgb >> 8, rgb);
  chooser.Flags = CC_FULLOPEN | CC_RGBINIT;
  if (!ChooseColorW(&chooser))
    return;
  const int picked = (GetRValue(chooser.rgbResult) << 16) |
                     (GetGValue(chooser.rgbResult) << 8) |
                     GetBValue(chooser.rgbResult);
  if (dark)
    appearance_.highlight_rgb_dark = picked;
  else
    appearance_.highlight_rgb = picked;
  dirty_ = true;
  UpdatePreview();
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::LoadCandidateFontLabel() {
  using namespace weasel::endfield;
  std::wstring token;
  CandidateFontInfo font;
  candidate_font_label_.clear();
  if (LoadCandidateFontSelection(token) && QueryCandidateFont(token, font))
    candidate_font_label_ = CandidateFontLabel(font);
}

void SettingsWindow::ChangeCandidateFont(bool restore) {
  using namespace weasel::endfield;
  std::wstring error;
  std::filesystem::path source;
  if (!restore) {
    source = PickOpenFile(dialog_, L"导入候选字体", L"*.ttf;*.otf",
                          L"TrueType / OpenType 字体", &error);
    if (source.empty()) {
      if (!error.empty()) SetStatus(error, true);
      return;
    }
  }
  if (!BeginBusy(restore ? L"正在恢复方案字体…" : L"正在校验并导入字体…"))
    return;
  std::wstring previous;
  LoadCandidateFontSelection(previous);
  const auto apply = [&]() -> int {
    if (restore)
      return ResetCandidateFontSelection() ? 0 : 1;
    CandidateFontInfo info;
    CandidateFontError result;
    if (!ImportCandidateFont(source, info, result)) {
      error = CandidateFontErrorText(result);
      return 1;
    }
    return SaveCandidateFontSelection(info.token) ? 0 : 1;
  };
  const auto rollback = [&]() {
    if (!(previous.empty() ? ResetCandidateFontSelection() :
                             SaveCandidateFontSelection(previous)))
      throw std::runtime_error("could not restore the candidate font selection");
  };
  const bool saved = callbacks_.run_maintenance &&
                     callbacks_.run_maintenance(apply, rollback) == 0;
  EndBusy();
  LoadCandidateFontLabel();
  UpdateControlState();
  UpdatePreview();
  SetStatus(saved ? (restore ? L"已恢复方案字体。" : L"已导入并使用候选字体。") :
                    (error.empty() ? L"未能应用字体。" : error), !saved);
}

void SettingsWindow::UpdateThemeAfterDraft() {
  const Palette before = palette_;
  InitPalette();
  if (before.dark != palette_.dark || before.high_contrast != palette_.high_contrast) {
    RecreateBrushes();
    ApplyWindowTheme();
    ApplyListTheme();
    InvalidateRect(dialog_, nullptr, FALSE);
  }
}

// ---------------------------------------------------------------------------
// Schemas

void SettingsWindow::ReloadSchemas() {
  std::wstring error;
  std::vector<SchemaItem> loaded;
  if (!LoadSchemas(&loaded, &error)) {
    SetStatus(error.empty() ? L"无法读取方案列表。" : error, true);
    return;
  }
  schemas_ = std::move(loaded);
  schemas_loaded_ = true;
  if (install_picker_)
    weasel::deployer::PreselectDefaultSchemas(&schemas_);
  PopulateSchemas();
  UpdateSchemaDetails();
}

void SettingsWindow::PopulateSchemas() {
  auto it = controls_.find(kSchemaList);
  if (it == controls_.end())
    return;
  HWND list = it->second;
  ResetOwnerDrawList(list, S(56));
  for (size_t i = 0; i < schemas_.size(); ++i) {
    const auto label = std::to_wstring(i + 1) + L" " + schemas_[i].name;
    SendMessageW(list, LB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(label.c_str()));
    SendMessageW(list, LB_SETITEMDATA, static_cast<WPARAM>(i),
                 static_cast<LPARAM>(i));
  }
  if (!schemas_.empty()) {
    SendMessageW(list, LB_SETCURSEL, 0, 0);
    UpdateSchemaDetails();
  }
  ShowWindow(list, schemas_.empty() ? SW_HIDE : SW_SHOW);
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::UpdateSchemaDetails() {
  auto list_it = controls_.find(kSchemaList);
  if (list_it == controls_.end())
    return;
  const int index =
      static_cast<int>(SendMessageW(list_it->second, LB_GETCURSEL, 0, 0));
  std::wstring details;
  std::wstring hotkeys;
  if (index >= 0 && index < static_cast<int>(schemas_.size())) {
    const auto& schema = schemas_[index];
    details = schema.description.empty() ? L"（此方案没有提供说明。）"
                                          : schema.description;
    details += L"\n\n";
    details += L"方案 ID：" + u8tow(schema.id);
    if (!schema.author.empty())
      details += L"\n作者：" + schema.author;
  } else {
    details = L"选择一个方案查看说明。";
  }
  SetWindowTextW(controls_[kSchemaDesc], details.c_str());
  if (controls_.count(kSchemaHotkeys))
    SetWindowTextW(controls_[kSchemaHotkeys], hotkeys.c_str());
  InvalidateRect(controls_[kSchemaDesc], nullptr, TRUE);
}

void SettingsWindow::ApplySchemaSelection() {
  std::vector<std::string> selected;
  for (const auto& schema : schemas_) {
    if (schema.selected)
      selected.push_back(schema.id);
  }
  if (install_picker_ && schemas_.empty()) {
    // Nothing is available to choose. Complete the installation with the
    // existing configuration instead of locking the user out of "安装".
    if (install_selection_)
      install_selection_->clear();
    if (preview_)
      preview_->Hide();
    EndDialog(dialog_, IDOK);
    return;
  }
  if (selected.empty()) {
    SetStatus(install_picker_
                  ? L"至少选择一个输入方案；也可以跳过并沿用现有方案。"
                  : L"至少需要保留一个输入方案。",
              true);
    return;
  }
  if (install_picker_) {
    if (!BeginBusy(L"正在应用所选方案并部署，请稍候…"))
      return;
    std::wstring error;
    // The deployment runs on this thread with its original transaction and
    // rollback; only the progress window sits on its own UI thread, so it
    // keeps repainting and moving while Rime compiles the workspace.
    const int outcome = RunWithDeployProgress(
        dialog_, DeployTheme(), L"正在应用并部署输入方案",
        [&](DeployProgressSession& session) -> int {
          for (;;) {
            std::wstring attempt_error;
            if (ApplySchemas(callbacks_, selected, &attempt_error))
              return 0;
            error = attempt_error.empty() ? L"方案未能应用。" : attempt_error;
            session.Fail(error);
            const std::wstring message =
                error + L"\n\n重试会重新保存方案选择并再次部署；取消会保留原选择，"
                        L"可稍后从托盘菜单重新部署。";
            if (MessageBoxW(dialog_, message.c_str(), L"部署失败",
                            MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY)
              return 1;
            session.Stage(L"正在重试部署", 1, 4);
          }
        });
    EndBusy();
    if (outcome != 0) {
      SetStatus(error.empty() ? L"方案未应用。" : error, true);
      InvalidateRect(dialog_, nullptr, FALSE);
      return;
    }
    if (install_selection_)
      *install_selection_ = selected;
    if (preview_)
      preview_->Hide();
    EndDialog(dialog_, IDOK);
    return;
  }
  const auto prompt =
      L"应用 " + std::to_wstring(selected.size()) +
      L" 个输入方案并部署？输入服务会短暂进入维护模式。";
  if (MessageBoxW(dialog_, prompt.c_str(), L"确认应用方案",
                  MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
    return;
  if (!BeginBusy(L"正在保存方案并部署…"))
    return;
  std::wstring error;
  if (ApplySchemas(callbacks_, selected, &error)) {
    SetStatus(L"方案已应用并部署。");
    ReloadSchemas();
  } else {
    SetStatus(error.empty() ? L"方案未应用。" : error, true);
  }
  EndBusy();
}

void SettingsWindow::ToggleSchemaSelection(int index) {
  if (index < 0 || index >= static_cast<int>(schemas_.size()))
    return;
  if (schemas_[index].selected) {
    const int enabled = static_cast<int>(std::count_if(
        schemas_.begin(), schemas_.end(),
        [](const SchemaItem& schema) { return schema.selected; }));
    if (enabled <= 1) {
      SetStatus(install_picker_ ? L"至少保留一个输入方案。"
                                : L"至少需要保留一个输入方案。",
                true);
      return;
    }
  }
  schemas_[index].selected = !schemas_[index].selected;
  if (status_error_) {
    status_.clear();
    status_error_ = false;
  }
  if (controls_.count(kSchemaList))
    InvalidateRect(controls_[kSchemaList], nullptr, FALSE);
  InvalidateRect(dialog_, nullptr, FALSE);
  UpdateSchemaDetails();
}

// Owner-draw fixed list boxes size their scroll page from the row height that
// was in effect when items were added. Setting LB_SETITEMHEIGHT afterwards
// leaves that page stale, so the control believes every row fits: no scrollbar,
// no wheel scrolling, and rows below the fold are unreachable. Clearing the
// content and applying the height here forces every populate path through the
// only ordering that works.
void SettingsWindow::ResetOwnerDrawList(HWND list, int row_height) {
  SendMessageW(list, LB_RESETCONTENT, 0, 0);
  SendMessageW(list, LB_SETITEMHEIGHT, 0, row_height);
}

bool SettingsWindow::ForwardWheelToCursor(int delta, LPARAM screen_point) {
  POINT point{static_cast<short>(LOWORD(screen_point)),
              static_cast<short>(HIWORD(screen_point))};
  HWND target = WindowFromPoint(point);
  if (!target)
    return false;
  for (const int id : {kSchemaList, kSchemeList, kDictList, kBackupList}) {
    const auto control = controls_.find(id);
    if (control == controls_.end() || control->second != target)
      continue;
    SendMessageW(target, WM_MOUSEWHEEL, MAKEWPARAM(0, delta), screen_point);
    return true;
  }
  return false;
}

void SettingsWindow::OnSchemaListClick(HWND list, LPARAM lparam) {
  const LRESULT hit = SendMessageW(list, LB_ITEMFROMPOINT, 0, lparam);
  if (HIWORD(hit) != 0)
    return;
  const int index = static_cast<int>(LOWORD(hit));
  if (index < 0 || index >= static_cast<int>(schemas_.size()))
    return;
  if (!install_picker_) {
    // In Settings a row click still selects the row. Only the drawn checkbox
    // toggles, so a click on the name keeps browsing the detail pane.
    RECT item{};
    if (SendMessageW(list, LB_GETITEMRECT, static_cast<WPARAM>(index),
                     reinterpret_cast<LPARAM>(&item)) == LB_ERR)
      return;
    const int box_left = item.left + S(12);
    const int x = GET_X_LPARAM(lparam);
    if (x < box_left - S(6) || x > box_left + S(16) + S(6))
      return;
  }
  ToggleSchemaSelection(index);
}

void SettingsWindow::ImportRecipes(bool folder) {
  if (!BeginBusy(folder ? L"正在检查方案文件夹…" : L"正在检查方案文件…"))
    return;
  std::wstring status;
  std::wstring error;
  if (weasel::deployer::ImportRecipes(callbacks_, dialog_, folder, false,
                                      &status, &error)) {
    if (!status.empty())
      SetStatus(status);
    ReloadSchemas();
  } else {
    SetStatus(error.empty() ? L"导入未完成。" : error, true);
  }
  EndBusy();
}

void SettingsWindow::ImportRecipePackage() {
  if (!BeginBusy(L"正在解压并检查方案包…"))
    return;
  std::wstring status;
  std::wstring error;
  if (weasel::deployer::ImportRecipes(callbacks_, dialog_, false, true,
                                      &status, &error)) {
    if (!status.empty())
      SetStatus(status);
    ReloadSchemas();
  } else {
    SetStatus(error.empty() ? L"导入未完成。" : error, true);
  }
  EndBusy();
}

// ---------------------------------------------------------------------------
// Dictionaries

void SettingsWindow::ReloadDictionaries() {
  std::wstring error;
  std::vector<DictionaryItem> loaded;
  std::wstring snapshot;
  if (!LoadDictionaries(&loaded, &snapshot, &error)) {
    SetStatus(error.empty() ? L"无法读取用户词典。" : error, true);
    return;
  }
  dictionaries_ = std::move(loaded);
  snapshot_dir_ = std::move(snapshot);
  dictionaries_loaded_ = true;
  PopulateDictionaries();
  UpdateDictionaryDetails();
}

void SettingsWindow::PopulateDictionaries() {
  auto it = controls_.find(kDictList);
  if (it == controls_.end())
    return;
  HWND list = it->second;
  ResetOwnerDrawList(list, S(48));
  for (size_t i = 0; i < dictionaries_.size(); ++i) {
    SendMessageW(list, LB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(dictionaries_[i].name.c_str()));
    SendMessageW(list, LB_SETITEMDATA, static_cast<WPARAM>(i),
                 static_cast<LPARAM>(i));
  }
  if (!dictionaries_.empty())
    SendMessageW(list, LB_SETCURSEL, 0, 0);
  ShowWindow(list, dictionaries_.empty() ? SW_HIDE : SW_SHOW);
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::UpdateDictionaryDetails() {
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::BackupDictionary() {
  const int index = static_cast<int>(
      SendMessageW(controls_[kDictList], LB_GETCURSEL, 0, 0));
  if (index < 0 || index >= static_cast<int>(dictionaries_.size())) {
    SetStatus(L"请先选择一个用户词典。", true);
    return;
  }
  if (!BeginBusy(L"正在备份词典快照…"))
    return;
  std::wstring snapshot;
  std::wstring error;
  const auto name = dictionaries_[index].name;
  if (weasel::deployer::BackupDictionary(callbacks_, name, &snapshot, &error)) {
    SetStatus(L"已备份 " + name + L" 的快照：\n" + snapshot);
  } else {
    SetStatus(error.empty() ? L"词典快照未生成。" : error, true);
  }
  EndBusy();
}

void SettingsWindow::RestoreDictionary() {
  const int index = static_cast<int>(
      SendMessageW(controls_[kDictList], LB_GETCURSEL, 0, 0));
  if (index < 0 || index >= static_cast<int>(dictionaries_.size())) {
    SetStatus(L"请先选择一个用户词典。", true);
    return;
  }
  std::wstring error;
  const auto path = PickOpenFile(
      dialog_, L"选择用户词典快照",
      L"*.userdb.txt;*.userdb.kct.snapshot", L"用户词典快照", &error);
  if (path.empty()) {
    if (!error.empty())
      SetStatus(error, true);
    return;
  }
  if (MessageBoxW(dialog_,
                  (L"用所选快照恢复 " + dictionaries_[index].name +
                   L"？当前词库内容会被替换。")
                      .c_str(),
                  L"确认恢复词典", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) !=
      IDYES)
    return;
  if (!BeginBusy(L"正在恢复词典快照…"))
    return;
  if (weasel::deployer::RestoreDictionary(callbacks_, path.wstring(), &error))
    SetStatus(L"词典快照已恢复：" + path.wstring());
  else
    SetStatus(error.empty() ? L"词典快照未恢复。" : error, true);
  EndBusy();
}

void SettingsWindow::ExportDictionary() {
  const int index = static_cast<int>(
      SendMessageW(controls_[kDictList], LB_GETCURSEL, 0, 0));
  if (index < 0 || index >= static_cast<int>(dictionaries_.size())) {
    SetStatus(L"请先选择一个用户词典。", true);
    return;
  }
  const auto name = dictionaries_[index].name;
  std::wstring error;
  const auto initial = name + L"_export.txt";
  const auto path =
      PickSaveFile(dialog_, L"导出用户词典词条", L"*.txt", L"文本词条",
                   initial.c_str(), &error);
  if (path.empty()) {
    if (!error.empty())
      SetStatus(error, true);
    return;
  }
  if (!BeginBusy(L"正在导出词条…"))
    return;
  int count = 0;
  if (weasel::deployer::ExportDictionary(callbacks_, name, path, &count, &error))
    SetStatus(L"已导出 " + std::to_wstring(count) + L" 条词条：" +
              path.wstring());
  else
    SetStatus(error.empty() ? L"词条未导出。" : error, true);
  EndBusy();
}

void SettingsWindow::ImportDictionary() {
  const int index = static_cast<int>(
      SendMessageW(controls_[kDictList], LB_GETCURSEL, 0, 0));
  if (index < 0 || index >= static_cast<int>(dictionaries_.size())) {
    SetStatus(L"请先选择一个用户词典。", true);
    return;
  }
  const auto name = dictionaries_[index].name;
  std::wstring error;
  const auto path = PickOpenFile(dialog_, L"选择要导入的文本词条", L"*.txt",
                                 L"文本词条", &error);
  if (path.empty()) {
    if (!error.empty())
      SetStatus(error, true);
    return;
  }
  if (MessageBoxW(dialog_,
                  (L"把所选词条合并到 " + name +
                   L"？相同词条会按现有词典规则合并。")
                      .c_str(),
                  L"确认导入词条", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) !=
      IDYES)
    return;
  if (!BeginBusy(L"正在导入词条…"))
    return;
  int count = 0;
  if (weasel::deployer::ImportDictionary(callbacks_, name, path, &count, &error))
    SetStatus(L"已导入 " + std::to_wstring(count) + L" 条词条。");
  else
    SetStatus(error.empty() ? L"词条未导入。" : error, true);
  EndBusy();
}

// ---------------------------------------------------------------------------
// Backup and restore

void SettingsWindow::ReloadBackupFiles() {
  std::wstring error;
  std::vector<BackupFileItem> loaded;
  if (!ListBackupFiles(callbacks_, &loaded, &error)) {
    SetStatus(error.empty() ? L"无法读取配置文件列表。" : error, true);
    return;
  }
  backup_files_ = std::move(loaded);
  backup_loaded_ = true;
  restore_mode_ = false;
  PopulateBackupList();
}

void SettingsWindow::PopulateBackupList() {
  auto it = controls_.find(kBackupList);
  if (it == controls_.end())
    return;
  HWND list = it->second;
  ResetOwnerDrawList(list, S(32));
  if (restore_mode_) {
    for (size_t i = 0; i < manifest_items_.size(); ++i) {
      SendMessageW(list, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(manifest_items_[i].name.c_str()));
      SendMessageW(list, LB_SETITEMDATA, static_cast<WPARAM>(i),
                   static_cast<LPARAM>(i));
    }
    if (!manifest_items_.empty())
      SendMessageW(list, LB_SETSEL, TRUE, static_cast<LPARAM>(-1));
    SendMessageW(list, LB_SETCURSEL, 0, 0);
  } else {
    for (size_t i = 0; i < backup_files_.size(); ++i) {
      SendMessageW(list, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(backup_files_[i].name.c_str()));
      SendMessageW(list, LB_SETITEMDATA, static_cast<WPARAM>(i),
                   static_cast<LPARAM>(i));
    }
    if (!backup_files_.empty())
      SendMessageW(list, LB_SETSEL, TRUE, static_cast<LPARAM>(-1));
    SendMessageW(list, LB_SETCURSEL, 0, 0);
  }
  ShowWindow(list, (restore_mode_ ? manifest_items_ : backup_files_).empty()
                       ? SW_HIDE
                       : SW_SHOW);
  for (int id : {kBackupCreate, kBackupPick})
    ShowWindow(controls_[id], restore_mode_ ? SW_HIDE : SW_SHOW);
  ShowWindow(controls_[kBackupRestore], restore_mode_ ? SW_SHOW : SW_HIDE);
  ShowWindow(controls_[kBackupCancel], restore_mode_ ? SW_SHOW : SW_HIDE);
  InvalidateRect(dialog_, nullptr, FALSE);
}

std::vector<std::wstring> SettingsWindow::SelectedBackupNames() const {
  std::vector<std::wstring> names;
  auto it = controls_.find(kBackupList);
  if (it == controls_.end())
    return names;
  const int count = static_cast<int>(
      SendMessageW(it->second, LB_GETSELCOUNT, 0, 0));
  if (count <= 0)
    return names;
  std::vector<int> selected(static_cast<size_t>(count));
  SendMessageW(it->second, LB_GETSELITEMS,
               static_cast<WPARAM>(count),
               reinterpret_cast<LPARAM>(selected.data()));
  const auto& source = restore_mode_ ? manifest_items_ : backup_files_;
  for (int index : selected) {
    if (index >= 0 && index < static_cast<int>(source.size()))
      names.push_back(source[index].name);
  }
  return names;
}

void SettingsWindow::CreateBackupArchive() {
  const auto names = SelectedBackupNames();
  if (names.empty()) {
    SetStatus(L"请至少选择一个配置文件。", true);
    return;
  }
  std::wstring error;
  const auto parent = PickFolder(dialog_, L"选择新备份目录的保存位置", &error);
  if (parent.empty()) {
    if (!error.empty())
      SetStatus(error, true);
    return;
  }
  if (!BeginBusy(L"正在建立配置备份…"))
    return;
  std::filesystem::path created;
  if (CreateBackup(callbacks_, names, parent, &created, &error))
    SetStatus(L"已备份 " + std::to_wstring(names.size()) + L" 个文件：\n" +
              created.wstring());
  else
    SetStatus(error.empty() ? L"备份未建立。" : error, true);
  EndBusy();
}

void SettingsWindow::ReadBackupManifest() {
  std::wstring error;
  const auto path = PickOpenFile(dialog_, L"选择配置备份清单", L"*.tsv",
                                 L"Endfield-backup.tsv", &error);
  if (path.empty()) {
    if (!error.empty())
      SetStatus(error, true);
    return;
  }
  std::vector<BackupManifestItem> loaded;
  if (!weasel::deployer::ReadBackupManifest(path, &loaded, &error)) {
    SetStatus(error.empty() ? L"无法读取备份清单。" : error, true);
    return;
  }
  manifest_path_ = path;
  manifest_items_ = std::move(loaded);
  restore_mode_ = true;
  status_.clear();
  status_error_ = false;
  PopulateBackupList();
  SetDefaultButton();
  if (manifest_items_.empty())
    SetStatus(L"备份清单为空。", true);
}

void SettingsWindow::RestoreBackupArchive() {
  const auto names = SelectedBackupNames();
  if (names.empty()) {
    SetStatus(L"请至少选择一个要恢复的文件。", true);
    return;
  }
  if (!BeginBusy(L"正在校验并恢复配置…"))
    return;
  std::wstring status;
  std::wstring error;
  if (RestoreBackup(callbacks_, dialog_, manifest_path_, names, &status, &error)) {
    if (!status.empty())
      SetStatus(status);
    ExitRestoreMode();
  } else {
    SetStatus(error.empty() ? L"恢复未完成。" : error, true);
  }
  EndBusy();
}

void SettingsWindow::ExitRestoreMode() {
  restore_mode_ = false;
  manifest_items_.clear();
  manifest_path_.clear();
  ReloadBackupFiles();
  SetDefaultButton();
}

void SettingsWindow::OpenClassicSettings() {
  if (dirty_ &&
      MessageBoxW(dialog_,
                  L"有未保存的外观更改。打开经典设置前要放弃这些更改吗？",
                  L"未保存的外观", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) !=
          IDYES)
    return;
  if (callbacks_.open_classic_settings) {
    if (!BeginBusy(L"正在打开经典设置…"))
      return;
    callbacks_.open_classic_settings();
    EndBusy();
    LoadAppearance();
    LoadStyleSettings();
    InitPalette();
    RecreateBrushes();
    ApplyWindowTheme();
    ApplyListTheme();
    SyncAppearanceControls();
    UpdatePreview();
    dirty_ = false;
    InvalidateRect(dialog_, nullptr, FALSE);
  }
}

void SettingsWindow::OpenDataFolder() {
  if (!callbacks_.user_data_dir.empty())
    ShellExecuteW(nullptr, L"open", callbacks_.user_data_dir.c_str(), nullptr,
                  nullptr, SW_SHOWNORMAL);
}

void SettingsWindow::ChangeDataFolder() {
  if (!callbacks_.change_data_directory)
    return;
  std::wstring error, status;
  const auto target = PickFolder(dialog_, L"选择新的方案数据目录（空文件夹）", &error);
  if (target.empty()) {
    if (!error.empty()) SetStatus(error, true);
    return;
  }
  if (target == callbacks_.user_data_dir)
    return;
  const auto message = L"将方案、设置及词库复制到：\n" + target.wstring() +
      L"\n\n原目录不会删除。应用后此窗口将关闭。" +
      (dirty_ ? L"未保存的设置不会带到新目录。" : L"");
  if (MessageBoxW(dialog_, message.c_str(), L"更改方案数据目录",
                  MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
    return;
  if (!BeginBusy(L"正在复制和检查方案数据…"))
    return;
  if (callbacks_.change_data_directory(target, &status, &error) == 0) {
    if (preview_) preview_->Hide();
    EndDialog(dialog_, IDOK);
    return;
  }
  EndBusy();
  SetStatus(error.empty() ? L"无法更改方案数据目录，仍使用原位置。" : error, true);
}

void SettingsWindow::ShowFontLicense() {
  MessageBoxW(dialog_, SairaLicenseText(), L"Saira · SIL Open Font License 1.1",
              MB_OK | MB_ICONINFORMATION);
}

// ---------------------------------------------------------------------------
// Commands

bool SettingsWindow::OnCommand(int id, int notification) {
  if (busy_)
    return TRUE;
  if (install_picker_) {
    if (id == IDCANCEL && notification == BN_CLICKED) {
      RequestClose();
      return TRUE;
    }
    if (id == kSchemaApply && notification == BN_CLICKED) {
      ApplySchemaSelection();
      return TRUE;
    }
    if (id == kSchemaList && notification == LBN_SELCHANGE) {
      UpdateSchemaDetails();
      InvalidateRect(dialog_, nullptr, FALSE);
      return TRUE;
    }
    return FALSE;
  }
  if (id >= kNavFirst && id <= kNavLast &&
      notification == BN_CLICKED) {
    SwitchPage(static_cast<SettingsPage>(id - kNavFirst));
    return TRUE;
  }
  if (id == IDCANCEL && notification == BN_CLICKED) {
    RequestClose();
    return TRUE;
  }
  if (id >= kThemeEndfield && id <= kThemeClassic &&
      notification == BN_CLICKED) {
    const int theme = id == kThemeEndfield ? 1 : 0;
    SendMessageW(controls_[kThemeEndfield], BM_SETCHECK,
                 theme == 1 ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(controls_[kThemeClassic], BM_SETCHECK,
                 theme == 0 ? BST_CHECKED : BST_UNCHECKED, 0);
    appearance_.theme = theme;
    dirty_ = true;
    UpdateControlState();
    UpdateThemeAfterDraft();
    UpdatePreview();
    InvalidateRect(dialog_, nullptr, FALSE);
    return TRUE;
  }
  if (id >= kColorSystem && id <= kColorDark && notification == BN_CLICKED) {
    for (int control : {kColorSystem, kColorLight, kColorDark})
      SendMessageW(controls_[control], BM_SETCHECK,
                   control == id ? BST_CHECKED : BST_UNCHECKED, 0);
    appearance_.color_mode = id == kColorSystem ? 0 : (id == kColorLight ? 1 : 2);
    dirty_ = true;
    UpdateThemeAfterDraft();
    UpdatePreview();
    InvalidateRect(dialog_, nullptr, FALSE);
    return TRUE;
  }
  if ((id == kSchemeTargetLight || id == kSchemeTargetDark) &&
      notification == BN_CLICKED) {
    scheme_target_dark_ = id == kSchemeTargetDark;
    SendMessageW(controls_[kSchemeTargetLight], BM_SETCHECK,
                 scheme_target_dark_ ? BST_UNCHECKED : BST_CHECKED, 0);
    SendMessageW(controls_[kSchemeTargetDark], BM_SETCHECK,
                 scheme_target_dark_ ? BST_CHECKED : BST_UNCHECKED, 0);
    UpdateSchemeSelection();
    UpdatePreview();
    return TRUE;
  }
  if (id == kSchemeList && notification == LBN_SELCHANGE) {
    const int index = static_cast<int>(
        SendMessageW(controls_[kSchemeList], LB_GETCURSEL, 0, 0));
    if (index >= 0 && index < static_cast<int>(schemes_.size())) {
      if (scheme_target_dark_)
        dark_scheme_ = schemes_[index].color_scheme_id;
      else
        light_scheme_ = schemes_[index].color_scheme_id;
      dirty_ = true;
      ReloadBaseStyles();
      UpdatePreview();
      InvalidateRect(controls_[kSchemeList], nullptr, FALSE);
    }
    return TRUE;
  }
  if ((id >= kLayoutInherit && id <= kLayoutVerticalText) &&
      notification == BN_CLICKED) {
    for (int control : {kLayoutInherit, kLayoutVertical, kLayoutHorizontal,
                        kLayoutVerticalText})
      SendMessageW(controls_[control], BM_SETCHECK,
                   control == id ? BST_CHECKED : BST_UNCHECKED, 0);
    dirty_ = true;
    UpdateControlState();
    UpdatePreview();
    return TRUE;
  }
  if (id == kFullscreen && notification == BN_CLICKED) {
    const bool checked =
        SendMessageW(controls_[kFullscreen], BM_GETCHECK, 0, 0) != BST_CHECKED;
    SendMessageW(controls_[kFullscreen], BM_SETCHECK,
                 checked ? BST_CHECKED : BST_UNCHECKED, 0);
    dirty_ = true;
    UpdatePreview();
    return TRUE;
  }
  if (id == kInheritFont && notification == BN_CLICKED) {
    const bool checked =
        SendMessageW(controls_[kInheritFont], BM_GETCHECK, 0, 0) != BST_CHECKED;
    SendMessageW(controls_[kInheritFont], BM_SETCHECK,
                 checked ? BST_CHECKED : BST_UNCHECKED, 0);
    if (checked)
      SetDlgItemInt(dialog_, kFontPoint,
                    static_cast<UINT>(EffectiveFontPoint()), FALSE);
    dirty_ = true;
    UpdateControlState();
    UpdatePreview();
    return TRUE;
  }
  if (id == kFontPoint && notification == EN_KILLFOCUS) {
    BOOL translated = FALSE;
    UINT value = GetDlgItemInt(dialog_, kFontPoint, &translated, FALSE);
    if (!translated)
      value = static_cast<UINT>(EffectiveFontPoint());
    value = (std::max)(8u, (std::min)(72u, value));
    SetDlgItemInt(dialog_, kFontPoint, value, FALSE);
    dirty_ = true;
    UpdatePreview();
    return TRUE;
  }
  if (id == kLargeFont && notification == BN_CLICKED) {
    SendMessageW(controls_[kInheritFont], BM_SETCHECK, BST_UNCHECKED, 0);
    SetDlgItemInt(dialog_, kFontPoint, 24, FALSE);
    dirty_ = true;
    UpdateControlState();
    UpdatePreview();
    return TRUE;
  }
  if (id == kContours && notification == BN_CLICKED) {
    const bool checked =
        SendMessageW(controls_[kContours], BM_GETCHECK, 0, 0) != BST_CHECKED;
    SendMessageW(controls_[kContours], BM_SETCHECK,
                 checked ? BST_CHECKED : BST_UNCHECKED, 0);
    dirty_ = true;
    UpdatePreview();
    return TRUE;
  }
  if (id >= kMotionOff && id <= kMotionFull && notification == BN_CLICKED) {
    for (int control : {kMotionOff, kMotionLight, kMotionFull})
      SendMessageW(controls_[control], BM_SETCHECK,
                   control == id ? BST_CHECKED : BST_UNCHECKED, 0);
    dirty_ = true;
    UpdatePreview();
    return TRUE;
  }
  if ((id == kInlinePreedit || id == kTextHighlight || id == kInputStats) &&
      notification == BN_CLICKED) {
    const bool checked = SendMessageW(controls_[id], BM_GETCHECK, 0, 0) == BST_CHECKED;
    SendMessageW(controls_[id], BM_SETCHECK, checked ? BST_UNCHECKED : BST_CHECKED, 0);
    ReadDraft();
    dirty_ = true;
    UpdateControlState();
    UpdatePreview();
    InvalidateRect(dialog_, nullptr, FALSE);
    return TRUE;
  }
  if ((id == kCandidateCount || id == kCandidateSpacing) && notification == EN_CHANGE) {
    if (ready_) {
      dirty_ = true;
      UpdatePreview();
    }
    return TRUE;
  }
  if ((id == kHighlightColor || id == kHighlightColorDark) &&
      notification == BN_CLICKED) {
    PickHighlightColor(id == kHighlightColorDark);
    return TRUE;
  }
  if ((id == kImportCandidateFont || id == kResetCandidateFont) && notification == BN_CLICKED) {
    ChangeCandidateFont(id == kResetCandidateFont);
    return TRUE;
  }
  if ((id == kSaveAppearance || id == kSavePersonalization) && notification == BN_CLICKED) {
    SaveAppearance();
    return TRUE;
  }
  if (id == kReplayPreview && notification == BN_CLICKED) {
    if (preview_) {
      preview_->Hide();
      UpdatePreview();
    }
    return TRUE;
  }
  if (id == kResetAppearance && notification == BN_CLICKED) {
    ResetDraft();
    return TRUE;
  }

  if (id == kSchemaList && notification == LBN_SELCHANGE) {
    UpdateSchemaDetails();
    return TRUE;
  }
  if (id == kSchemaToggle && notification == BN_CLICKED) {
    ToggleSchemaSelection(static_cast<int>(
        SendMessageW(controls_[kSchemaList], LB_GETCURSEL, 0, 0)));
    return TRUE;
  }
  if (id == kSchemaApply && notification == BN_CLICKED) {
    ApplySchemaSelection();
    return TRUE;
  }
  if (id == kImportFolder && notification == BN_CLICKED) {
    ImportRecipes(true);
    return TRUE;
  }
  if (id == kImportPackage && notification == BN_CLICKED) {
    ImportRecipePackage();
    return TRUE;
  }
  if (id == kImportFile && notification == BN_CLICKED) {
    ImportRecipes(false);
    return TRUE;
  }
  if (id == kSchemaRefresh && notification == BN_CLICKED) {
    ReloadSchemas();
    SetStatus(L"方案列表已刷新。");
    return TRUE;
  }

  if (id == kDictList && notification == LBN_SELCHANGE) {
    UpdateDictionaryDetails();
    return TRUE;
  }
  if (id == kDictBackup && notification == BN_CLICKED) {
    BackupDictionary();
    return TRUE;
  }
  if (id == kDictRestore && notification == BN_CLICKED) {
    RestoreDictionary();
    return TRUE;
  }
  if (id == kDictExport && notification == BN_CLICKED) {
    ExportDictionary();
    return TRUE;
  }
  if (id == kDictImport && notification == BN_CLICKED) {
    ImportDictionary();
    return TRUE;
  }
  if (id == kDictRefresh && notification == BN_CLICKED) {
    ReloadDictionaries();
    SetStatus(L"用户词典列表已刷新。");
    return TRUE;
  }

  if (id == kBackupList && notification == LBN_SELCHANGE) {
    InvalidateRect(dialog_, nullptr, FALSE);
    return TRUE;
  }
  if (id == kBackupAll && notification == BN_CLICKED) {
    SendMessageW(controls_[kBackupList], LB_SETSEL, TRUE,
                 static_cast<LPARAM>(-1));
    InvalidateRect(dialog_, nullptr, FALSE);
    return TRUE;
  }
  if (id == kBackupNone && notification == BN_CLICKED) {
    SendMessageW(controls_[kBackupList], LB_SETSEL, FALSE,
                 static_cast<LPARAM>(-1));
    InvalidateRect(dialog_, nullptr, FALSE);
    return TRUE;
  }
  if (id == kBackupRefresh && notification == BN_CLICKED) {
    ReloadBackupFiles();
    SetStatus(L"配置文件列表已刷新。");
    return TRUE;
  }
  if (id == kBackupCreate && notification == BN_CLICKED) {
    CreateBackupArchive();
    return TRUE;
  }
  if (id == kBackupPick && notification == BN_CLICKED) {
    ReadBackupManifest();
    return TRUE;
  }
  if (id == kBackupRestore && notification == BN_CLICKED) {
    RestoreBackupArchive();
    return TRUE;
  }
  if (id == kBackupCancel && notification == BN_CLICKED) {
    ExitRestoreMode();
    SetStatus(L"已返回配置文件列表。");
    return TRUE;
  }

  if (id == kClassicSettings && notification == BN_CLICKED) {
    OpenClassicSettings();
    return TRUE;
  }
  if (id == kOpenDataFolder && notification == BN_CLICKED) {
    OpenDataFolder();
    return TRUE;
  }
  if (id == kChangeDataFolder && notification == BN_CLICKED) {
    ChangeDataFolder();
    return TRUE;
  }
  if (id == kFontLicense && notification == BN_CLICKED) {
    ShowFontLicense();
    return TRUE;
  }
  return FALSE;
}

// ---------------------------------------------------------------------------
// Painting

void SettingsWindow::OnPaint() {
  PAINTSTRUCT paint{};
  HDC target = BeginPaint(dialog_, &paint);
  RECT rect{};
  GetClientRect(dialog_, &rect);
  HDC dc = CreateCompatibleDC(target);
  HBITMAP bitmap = CreateCompatibleBitmap(target, rect.right, rect.bottom);
  HGDIOBJ old_bitmap = SelectObject(dc, bitmap);
  FillRect(dc, &rect, brush_paper_);
  if (!install_picker_)
    DrawNav(dc, nav_);
  DrawHeader(dc, content_);
  if (install_picker_) {
    DrawInstallPicker(dc, content_);
  } else {
    switch (page_) {
      case SettingsPage::Appearance:
        DrawAppearance(dc, content_);
        break;
      case SettingsPage::Schemas:
        DrawSchemas(dc, content_);
        break;
      case SettingsPage::Dictionary:
        DrawDictionary(dc, content_);
        break;
      case SettingsPage::Backup:
        DrawBackup(dc, content_);
        break;
      case SettingsPage::Advanced:
        DrawAdvanced(dc, content_);
        break;
      case SettingsPage::Personalization:
        DrawPersonalization(dc, content_);
        break;
    }
  }
  DrawFooter(dc, content_);
  BitBlt(target, 0, 0, rect.right, rect.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, old_bitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
  EndPaint(dialog_, &paint);
}

void SettingsWindow::DrawTextIn(HDC dc, HFONT font, const std::wstring& text,
                                RECT rect, COLORREF color, UINT flags,
                                int extra) {
  if (text.empty())
    return;
  HGDIOBJ old = SelectObject(dc, font ? FontFor(font) : nullptr);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, color);
  SetTextCharacterExtra(dc, extra);
  DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, flags);
  SetTextCharacterExtra(dc, 0);
  if (old)
    SelectObject(dc, old);
}

void SettingsWindow::DrawRule(HDC dc, int x1, int y, int x2, COLORREF color) {
  HPEN pen = CreatePen(PS_SOLID, 1, color);
  HGDIOBJ old = SelectObject(dc, pen);
  MoveToEx(dc, x1, y, nullptr);
  LineTo(dc, x2, y);
  SelectObject(dc, old);
  DeleteObject(pen);
}

void SettingsWindow::FillCut(HDC dc, const RECT& rect, COLORREF fill, int cut,
                             COLORREF border) {
  POINT points[5] = {
      {rect.left, rect.top},
      {rect.right, rect.top},
      {rect.right, rect.bottom - cut},
      {rect.right - cut, rect.bottom},
      {rect.left, rect.bottom},
  };
  const int width = (std::max)(1, int(rect.right - rect.left));
  const int height = (std::max)(1, int(rect.bottom - rect.top));
  cut = (std::min)(cut, (std::min)(width, height) / 2);
  points[2].y = rect.bottom - cut;
  points[3].x = rect.right - cut;
  HBRUSH brush = CreateSolidBrush(fill);
  HPEN pen = border == CLR_NONE ? nullptr : CreatePen(PS_SOLID, 1, border);
  HGDIOBJ old_brush = SelectObject(dc, brush);
  HGDIOBJ old_pen = SelectObject(dc, pen ? pen : GetStockObject(NULL_PEN));
  Polygon(dc, points, 5);
  SelectObject(dc, old_brush);
  SelectObject(dc, old_pen);
  DeleteObject(brush);
  if (pen)
    DeleteObject(pen);
}

void SettingsWindow::DrawFocus(HDC dc, const RECT& rect) {
  if (palette_.high_contrast) {
    RECT focus = rect;
    InflateRect(&focus, -S(3), -S(3));
    DrawFocusRect(dc, &focus);
    return;
  }
  RECT focus = {rect.left + S(3), rect.top + S(3),
                rect.right - S(3), rect.bottom - S(3)};
  HPEN pen = CreatePen(PS_DOT, 1, palette_.ink);
  HGDIOBJ old = SelectObject(dc, pen);
  HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
  Rectangle(dc, focus.left, focus.top, focus.right, focus.bottom);
  SelectObject(dc, old_brush);
  SelectObject(dc, old);
  DeleteObject(pen);
}

void SettingsWindow::DrawCheck(HDC dc, const RECT& rect, bool checked) {
  const int size = (std::min)(rect.bottom - rect.top, rect.right - rect.left);
  RECT box = {rect.left + (rect.right - rect.left - size) / 2,
              rect.top + (rect.bottom - rect.top - size) / 2,
              rect.left + (rect.right - rect.left + size) / 2,
              rect.top + (rect.bottom - rect.top + size) / 2};
  const COLORREF fill = checked
                            ? (palette_.high_contrast
                                   ? GetSysColor(COLOR_HIGHLIGHT)
                                   : palette_.signal)
                            : palette_.panel;
  HBRUSH brush = CreateSolidBrush(fill);
  FillRect(dc, &box, brush);
  DeleteObject(brush);
  HPEN border = CreatePen(PS_SOLID, 1, palette_.ink2);
  HGDIOBJ old = SelectObject(dc, border);
  HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
  Rectangle(dc, box.left, box.top, box.right, box.bottom);
  SelectObject(dc, old_brush);
  SelectObject(dc, old);
  DeleteObject(border);
  if (checked) {
    const int inset = (std::max)(2, size / 4);
    HPEN pen = CreatePen(PS_SOLID, (std::max)(1, S(1)),
                         palette_.high_contrast
                             ? GetSysColor(COLOR_HIGHLIGHTTEXT)
                             : palette_.onSignal);
    old = SelectObject(dc, pen);
    MoveToEx(dc, box.left + inset, box.top + size / 2, nullptr);
    LineTo(dc, box.left + size / 2 - 1, box.bottom - inset);
    LineTo(dc, box.right - inset, box.top + inset);
    SelectObject(dc, old);
    DeleteObject(pen);
  }
}

void SettingsWindow::DrawHatch(HDC dc, const RECT& rect) {
  const COLORREF color = Blend(palette_.paper, palette_.ink, 0.16);
  HPEN pen = CreatePen(PS_SOLID, 1, color);
  HGDIOBJ old = SelectObject(dc, pen);
  const int step = (std::max)(3, S(7));
  const int height = rect.bottom - rect.top;
  for (int x = rect.left - height; x < rect.right; x += step) {
    MoveToEx(dc, x, rect.bottom, nullptr);
    LineTo(dc, x + height, rect.top);
  }
  SelectObject(dc, old);
  DeleteObject(pen);
}

void SettingsWindow::DrawContours(HDC dc, const RECT& rect, COLORREF color,
                                  int corner, int count) {
  if (palette_.high_contrast)
    return;
  const int saved = SaveDC(dc);
  IntersectClipRect(dc, rect.left, rect.top, rect.right, rect.bottom);
  const int extent = S(count > 2 ? 130 : 92);
  const bool right = corner == 1 || corner == 3;
  const bool top = corner == 1 || corner == 2;
  const int x = right ? rect.right - extent : rect.left;
  const int y = top ? rect.top : rect.bottom - extent;
  const COLORREF background = rect.left < nav_.right ? palette_.nav : palette_.paper;
  HPEN pen = CreatePen(PS_SOLID, 1, Blend(background, color, 0.09));
  HGDIOBJ old = SelectObject(dc, pen);
  const auto draw = [&](const auto& source) {
    std::vector<POINT> points;
    for (const auto& point : source) {
      if (point.start && !points.empty()) {
        Polyline(dc, points.data(), static_cast<int>(points.size()));
        points.clear();
      }
      const float px = right ? 100.0f - point.x : point.x;
      const float py = top ? point.y : 100.0f - point.y;
      points.push_back({x + LONG(px * extent / 100.0f),
                        y + LONG(py * extent / 100.0f)});
    }
    if (!points.empty())
      Polyline(dc, points.data(), static_cast<int>(points.size()));
  };
  if (top)
    draw(weasel::kContour0);
  else
    draw(weasel::kContour1);
  SelectObject(dc, old);
  DeleteObject(pen);
  RestoreDC(dc, saved);
}

void SettingsWindow::DrawNav(HDC dc, const RECT& rect) {
  FillRect(dc, &rect, brush_nav_);
  DrawContours(dc, rect, palette_.navText, 0, 4);
  DrawContours(dc, {rect.left, rect.top, rect.right, rect.top + S(180)},
               palette_.navText, 2, 2);

  const int pad = S(20);
  DrawTextIn(dc, font_num_big_, L"ENDFIELD", {pad, S(24),
              rect.right - pad, S(58)}, palette_.navText,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, S(2));
  DrawTextIn(dc, font_small_, L"输入法设置", {pad, S(58),
              rect.right - pad, S(78)}, palette_.navMuted);
  DrawTextIn(dc, font_tiny_, L"SETTINGS // " + u8tow(WEASEL_VERSION),
             {pad, S(84), rect.right - pad, S(100)},
             palette_.navMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                    DT_NOPREFIX, S(1));
  HBRUSH accent = CreateSolidBrush(palette_.signal);
  FillRect(dc, &RECT{pad, S(110), pad + S(32), S(113)}, accent);
  DeleteObject(accent);

  int y = S(126);
  const int height = S(64);
  for (int i = 0; i <= kNavLast - kNavFirst; ++i) {
    auto it = controls_.find(kNavFirst + i);
    if (it == controls_.end())
      continue;
    RECT item = {S(12), y, rect.right - S(12), y + height};
    const bool current = static_cast<int>(page_) == i;
    if (current) {
      FillCut(dc, item, palette_.high_contrast
                            ? GetSysColor(COLOR_HIGHLIGHT)
                            : palette_.signal,
              S(7));
    } else {
      DrawRule(dc, item.left, item.bottom + S(2), item.right,
               Blend(palette_.nav, palette_.navMuted, 0.25));
    }
    const COLORREF ink = current
                             ? (palette_.high_contrast
                                    ? GetSysColor(COLOR_HIGHLIGHTTEXT)
                                    : palette_.onSignal)
                             : palette_.navText;
    const COLORREF muted = current ? ink : palette_.navMuted;
    DrawTextIn(dc, font_num_, kNavs[i].number,
               {item.left + S(16), item.top + S(12),
                item.left + S(42), item.top + S(52)},
               muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
               S(1));
    DrawTextIn(dc, font_nav_en_, kNavs[i].english,
               {item.left + S(46), item.top + S(10),
                item.right - S(10), item.top + S(28)},
               muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
               S(1));
    DrawTextIn(dc, font_nav_cn_, kNavs[i].chinese,
               {item.left + S(46), item.top + S(28),
                item.right - S(18), item.top + S(54)},
               ink);
    if (GetFocus() == it->second)
      DrawFocus(dc, item);
    y += height + S(8);
  }

  const int bottom = rect.bottom - S(22);
  DrawTextIn(dc, font_tiny_, L"END FIELD // IME",
             {pad, bottom - S(18), rect.right - pad, bottom},
             palette_.navMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                    DT_NOPREFIX, S(1));

  if (!palette_.high_contrast) {
    HBRUSH accent = CreateSolidBrush(palette_.signal);
    FillRect(dc, &RECT{rect.right - S(20), bottom - S(10),
                       rect.right - S(8), bottom + S(2)},
             accent);
    DeleteObject(accent);
  }
}

void SettingsWindow::DrawHeader(HDC dc, const RECT& content) {
  const int left = header_.left;
  const int right = header_.right;
  // Three-colour strip is only the opening rule of the screen.
  const int strip = (std::max)(1, S(3));
  const int third = (content.right - content.left) / 3;
  HBRUSH magenta = CreateSolidBrush(RGB(0xff, 0x00, 0xf0));
  HBRUSH yellow = CreateSolidBrush(palette_.signal);
  HBRUSH mint = CreateSolidBrush(RGB(0x00, 0xff, 0xa2));
  FillRect(dc, &RECT{content.left, 0, content.left + third, strip}, magenta);
  FillRect(dc, &RECT{content.left + third, 0, content.left + third * 2, strip},
           yellow);
  FillRect(dc, &RECT{content.left + third * 2, 0, content.right, strip}, mint);
  DeleteObject(magenta);
  DeleteObject(yellow);
  DeleteObject(mint);

  if (install_picker_) {
    DrawTextIn(dc, font_eyebrow_, L"// INSTALL",
              {left, S(18), right, S(38)}, palette_.ink2,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, S(2));
    DrawTextIn(dc, font_title_, L"安装 EndfieldIME",
              {left, S(34), right, S(76)}, palette_.ink,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_num_, L"1 / 1",
              {right - S(120), S(26), right, S(48)}, palette_.ink2,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    DrawTextIn(dc, font_tiny_, L"仅方案选择",
              {right - S(190), S(48), right, S(68)}, palette_.ink2,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    DrawRule(dc, left, S(80), right, palette_.rule);
    return;
  }

  const auto& english = kPageEnglish[static_cast<int>(page_)];
  const auto& chinese = kPageChinese[static_cast<int>(page_)];
  DrawTextIn(dc, font_eyebrow_, std::wstring(L"// ") + english,
             {left, S(18), right, S(38)}, palette_.ink2,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, S(2));
  DrawTextIn(dc, font_title_, chinese,
             {left, S(34), right, S(76)}, palette_.ink,
             DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
  wchar_t number[16] = {};
  swprintf_s(number, L"%02d / %02d", static_cast<int>(page_) + 1,
             kNavLast - kNavFirst + 1);
  DrawTextIn(dc, font_num_, number,
             {right - S(160), S(26), right, S(48)},
             palette_.ink2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  constexpr const wchar_t* subtitles[] = {L"实时预览", L"选择与导入", L"词库工具",
                                          L"配置快照", L"兼容与信息", L"编码与候选"};
  DrawTextIn(dc, font_tiny_, subtitles[static_cast<int>(page_)],
             {right - S(190), S(48), right, S(68)},
             palette_.ink2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  DrawRule(dc, left, S(80), right, palette_.rule);
}

void SettingsWindow::DrawSection(HDC dc, int x, int y, const wchar_t* english,
                                 const wchar_t* chinese) {
  DrawTextIn(dc, font_eyebrow_, std::wstring(L"// ") + english,
             {x, y, x + S(420), y + S(18)}, palette_.ink2,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, S(2));
  DrawTextIn(dc, font_ui_bold_, chinese,
             {x, y + S(14), x + S(420), y + S(38)},
             palette_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

void SettingsWindow::DrawAppearance(HDC dc, const RECT& content) {
  const int left = content.left + S(36);
  const int left_w = S(440);
  DrawSection(dc, left, S(94), L"THEME", L"主题与颜色");
  DrawTextIn(dc, font_small_, L"深浅模式",
             {left, S(178), left + left_w, S(194)},
             palette_.ink2);
  DrawSection(dc, left, S(244), L"TYPE", L"排版与候选");

  DrawTextIn(dc, font_small_, L"候选字号（8–72 pt）",
             {left, S(350), left + S(156), S(368)},
             palette_.ink2);
  DrawSection(dc, left, S(442), L"MOTION", L"候选动效");
  DrawTextIn(dc, font_tiny_,
             weasel::SystemAllowsEndfieldMotion()
                 ? L"轻量保留短反馈，完整播放候选入场；遵循系统动画设置。"
                 : L"系统已关闭动画；保存值不变，运行时不会播放。",
             {left, S(524), left + left_w, S(548)},
             palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);

  const int right_x = left + left_w + S(28);
  const int right = content.right - S(36);
  DrawSection(dc, right_x, S(94), L"CANDIDATE", L"候选预览");
  FillRect(dc, &preview_frame_, brush_panel_);
  HPEN pen = CreatePen(PS_SOLID, 1, palette_.rule);
  HGDIOBJ old = SelectObject(dc, pen);
  HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
  Rectangle(dc, preview_frame_.left, preview_frame_.top, preview_frame_.right,
            preview_frame_.bottom);
  SelectObject(dc, old_brush);
  SelectObject(dc, old);
  DeleteObject(pen);
  DrawHatch(dc, {preview_frame_.left, preview_frame_.bottom - S(18),
                 preview_frame_.right, preview_frame_.bottom});
  if (!preview_) {
    DrawTextIn(dc, font_small_, L"候选预览不可用；仍可保存设置。",
               {preview_frame_.left + S(14), preview_frame_.top + S(14),
                preview_frame_.right - S(14), preview_frame_.bottom - S(14)},
               palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);
  }
  const auto layout = appearance_.layout < 0
                          ? L"继承方案"
                          : (appearance_.layout % 3 == 0
                                 ? L"纵向"
                                 : (appearance_.layout % 3 == 1 ? L"横向"
                                                                : L"竖排"));
  const bool fullscreen = appearance_.layout >= 3;
  const auto scheme = FindScheme(scheme_target_dark_ ? dark_scheme_ : light_scheme_);
  std::wstring field = L"布局 " + std::wstring(layout) + L" │ 字号 " +
                       std::to_wstring(appearance_.font_point == 0
                                           ? EffectiveFontPoint()
                                           : appearance_.font_point) +
                       L" pt │ 配色 " +
                       (scheme ? u8tow(scheme->name)
                               : (light_scheme_.empty() ? L"默认"
                                                        : u8tow(light_scheme_)));
  if (fullscreen)
    field += L" │ 全屏";
  DrawTextIn(dc, font_small_, field,
             {right_x, S(350), right, S(372)}, palette_.ink2,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  DrawSection(dc, right_x, S(376), L"SCHEME", L"配色方案");
  if (!style_settings_) {
    DrawTextIn(dc, font_small_, L"当前 Rime 配置不可读，配色方案不可用。",
               {right_x, S(430), right, S(470)}, palette_.ink2,
               DT_LEFT | DT_TOP | DT_WORDBREAK);
  } else if (schemes_.empty()) {
    DrawTextIn(dc, font_small_, L"没有可用的预设配色方案。",
               {right_x, S(430), right, S(470)}, palette_.ink2,
               DT_LEFT | DT_TOP | DT_WORDBREAK);
  } else {
    DrawEmptyList(dc, {right_x, S(430), right, S(590)});
  }
  if (!preview_note_.empty())
    DrawTextIn(dc, font_tiny_, preview_note_,
               {right_x, S(346), right, S(372)}, palette_.ink2,
               DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS);
  DrawTextIn(dc, font_tiny_,
             L"配色的深浅分别保存；选择深色配色时上方预览切换为深色。",
             {right_x, S(594), right, S(622)}, palette_.ink2,
             DT_LEFT | DT_TOP | DT_WORDBREAK);
  (void)content;
}

void SettingsWindow::DrawSchemas(HDC dc, const RECT& content) {
  const int left = content.left + S(36);
  const int list_w = S(500);
  DrawSection(dc, left, S(94), L"SCHEMAS", L"输入方案");
  auto count = std::count_if(schemas_.begin(), schemas_.end(),
                             [](const SchemaItem& schema) {
                               return schema.selected;
                             });
  DrawTextIn(dc, font_num_,
             L"已启用 " + std::to_wstring(count) + L" / 共 " +
                 std::to_wstring(schemas_.size()),
             {left, S(66), left + list_w, S(86)}, palette_.ink2,
             DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  DrawEmptyList(dc, list_frame_);
  const int detail_x = list_frame_.right + S(28);
  DrawSection(dc, detail_x, S(94), L"DETAIL", L"方案详情");
  const int index = controls_.count(kSchemaList)
                        ? static_cast<int>(SendMessageW(
                              controls_[kSchemaList], LB_GETCURSEL, 0, 0))
                        : -1;
  if (index >= 0 && index < static_cast<int>(schemas_.size())) {
    const auto& schema = schemas_[index];
    DrawTextIn(dc, font_ui_bold_, schema.name,
               {detail_x, S(122), content.right - S(36),
                S(146)},
               palette_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                 DT_END_ELLIPSIS);
    DrawTextIn(dc, font_num_, u8tow(schema.id),
               {detail_x, S(148), content.right - S(36),
                S(168)},
               palette_.ink2);
    if (!schema.author.empty())
      DrawTextIn(dc, font_tiny_, L"作者 " + schema.author,
                 {detail_x, S(170), content.right - S(36),
                  S(186)},
                 palette_.ink2);
    DrawTextIn(dc, font_tiny_, L"// DESCRIPTION",
               {detail_x, S(190), content.right - S(36),
                S(208)},
               palette_.ink2, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                  DT_NOPREFIX, S(1));
    DrawTextIn(dc, font_tiny_, L"快捷键（方案切换热键，沿用经典设置）",
               {detail_x, S(415), content.right - S(36),
                S(438)},
               palette_.ink2);
    DrawTextIn(dc, font_tiny_, L"导入只新增文件，不覆盖已有设置；应用后写入 Rime 设置并部署，至少保留一个方案。",
               {detail_x, S(476), content.right - S(36),
                S(500)},
               palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);
  } else {
    DrawEmptyState(dc, list_frame_, schemas_.empty() ? L"尚无输入方案；可导入方案压缩包、文件夹或 YAML 文件。" : L"请选择一个方案。");
    DrawTextIn(dc, font_small_, L"选择一个方案查看详情。",
               {detail_x, S(122), content.right - S(36),
                S(150)},
               palette_.ink2);
  }

}

void SettingsWindow::DrawInstallPicker(HDC dc, const RECT& content) {
  const int left = list_frame_.left;
  const int right = content.right - S(40);
  const int count = static_cast<int>(std::count_if(
      schemas_.begin(), schemas_.end(),
      [](const SchemaItem& schema) { return schema.selected; }));

  DrawSection(dc, left, S(96), L"SCHEMAS", L"选择输入方案");
  DrawTextIn(dc, font_num_,
             L"已选 " + std::to_wstring(count) + L" / 共 " +
                 std::to_wstring(schemas_.size()) + L" 个方案",
             {left, S(124), list_frame_.right, S(144)}, palette_.ink2,
             DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  DrawEmptyList(dc, list_frame_);
  if (schemas_.empty())
    DrawEmptyState(dc, list_frame_,
                   L"尚未发现可用的输入方案。安装会继续，并沿用现有配置。");

  const int detail_x = list_frame_.right + S(28);
  DrawSection(dc, detail_x, S(96), L"AFTER INSTALL", L"安装完成后");

  const RECT notice = {detail_x, S(140), right, S(266)};
  FillRect(dc, &notice, brush_panel_);
  HPEN pen = CreatePen(PS_SOLID, 1, palette_.rule);
  HGDIOBJ old_pen = SelectObject(dc, pen);
  HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
  Rectangle(dc, notice.left, notice.top, notice.right, notice.bottom);
  SelectObject(dc, old_brush);
  SelectObject(dc, old_pen);
  DeleteObject(pen);
  if (!palette_.high_contrast) {
    HBRUSH accent = CreateSolidBrush(palette_.signal);
    FillRect(dc,
             &RECT{notice.left + S(16), notice.top + S(16),
                   notice.left + S(19), notice.bottom - S(16)},
             accent);
    DeleteObject(accent);
  }
  DrawTextIn(dc, font_ui_bold_, L"在任意文本框中切换到 EndfieldIME",
             {notice.left + S(32), notice.top + S(12), notice.right - S(16),
              notice.top + S(38)},
             palette_.ink);
  DrawTextIn(dc, font_small_,
             L"正常输入文字后按 F4，即可切换当前输入方案与选项。",
             {notice.left + S(32), notice.top + S(44), notice.right - S(16),
              notice.top + S(76)},
             palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);
  DrawTextIn(dc, font_tiny_,
             L"用 Win+Space 或语言栏启用 EndfieldIME；安装完成后仍可随时按 F4 更改。",
             {notice.left + S(32), notice.top + S(84), notice.right - S(16),
              notice.top + S(114)},
             palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);

  DrawSection(dc, detail_x, S(282), L"SCHEMA", L"方案详情");
  DrawRule(dc, detail_x, S(478), right, palette_.rule);
  DrawTextIn(dc, font_num_, L"已选 " + std::to_wstring(count) + L" 个方案",
             {detail_x, S(486), right, S(508)}, palette_.ink2);
  DrawTextIn(dc, font_tiny_,
             L"安装会写入 Rime 设置并立即部署；跳过后沿用现有方案完成安装。",
             {detail_x, S(516), right, S(568)}, palette_.ink2,
             DT_LEFT | DT_TOP | DT_WORDBREAK);
  (void)content;
}

void SettingsWindow::DrawDictionary(HDC dc, const RECT& content) {
  const int left = content.left + S(36);
  const int list_w = S(500);
  DrawSection(dc, left, S(94), L"USER DICTIONARY", L"用户词典");
  DrawTextIn(dc, font_num_,
             L"共 " + std::to_wstring(dictionaries_.size()) + L" 个用户词典",
             {left, S(66), left + list_w, S(86)}, palette_.ink2,
             DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  DrawEmptyList(dc, list_frame_);
  const int detail_x = list_frame_.right + S(28);
  DrawSection(dc, detail_x, S(94), L"DETAIL", L"词库工具");
  const int index = controls_.count(kDictList)
                        ? static_cast<int>(
                              SendMessageW(controls_[kDictList], LB_GETCURSEL, 0, 0))
                        : -1;
  if (index >= 0 && index < static_cast<int>(dictionaries_.size())) {
    DrawTextIn(dc, font_ui_bold_, dictionaries_[index].name,
               {detail_x, S(122), content.right - S(36),
                S(148)},
               palette_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                 DT_END_ELLIPSIS);
    DrawTextIn(dc, font_tiny_, L"快照目录",
               {detail_x, S(154), content.right - S(36),
                S(172)},
               palette_.ink2);
    DrawTextIn(dc, font_tiny_,
               snapshot_dir_.empty() ? L"（本次会话尚未取得同步目录）" : snapshot_dir_,
               {detail_x, S(174), content.right - S(36),
                S(210)},
               palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK |
                                  DT_END_ELLIPSIS);
    DrawTextIn(dc, font_tiny_, L"备份与恢复走同一部署维护通道；导入会合并词条，不删除现有内容。",
               {detail_x, S(430), content.right - S(36),
                S(486)},
               palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);
  } else {
    DrawEmptyState(dc, list_frame_, dictionaries_.empty() ? L"当前没有用户词典；输入后会自动出现在这里。" : L"请选择一个用户词典查看可用操作。");
    DrawTextIn(dc, font_small_, L"选择一个用户词典查看可用操作。",
               {detail_x, S(122), content.right - S(36),
                S(150)},
               palette_.ink2);
  }
}

void SettingsWindow::DrawBackup(HDC dc, const RECT& content) {
  const int left = content.left + S(36);
  const int list_w = S(560);
  DrawSection(dc, left, S(94), L"BACKUP", L"备份与恢复");
  const auto names = SelectedBackupNames();
  uintmax_t selected_bytes = 0;
  const auto& source = restore_mode_ ? manifest_items_ : backup_files_;
  for (const auto& name : names) {
    auto it = std::find_if(source.begin(), source.end(),
                           [&](const auto& entry) { return entry.name == name; });
    if (it != source.end())
      selected_bytes += it->size;
  }
  DrawTextIn(dc, font_num_,
             L"已选 " + std::to_wstring(names.size()) + L" / " +
                 std::to_wstring(source.size()) +
                 (restore_mode_ ? L" 项" : L" 个文件"),
             {left, S(66), left + list_w, S(86)}, palette_.ink2,
             DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  DrawEmptyList(dc, list_frame_);
  const int detail_x = list_frame_.right + S(28);
  DrawSection(dc, detail_x, S(94), restore_mode_ ? L"RESTORE" : L"ARCHIVE",
              restore_mode_ ? L"恢复清单" : L"创建备份");
  std::wstring text;
  if (restore_mode_) {
    text = L"清单\n" + manifest_path_.filename().wstring() +
           L"\n\n所选文件先校验 SHA-256；同名冲突会单独询问，取消不会改动任何文件。";
  } else {
    text =
        L"备份只包含 Rime 顶层设置、方案和配套词典 YAML，不含用户词库、同步内容、脚本或编译缓存。"
        L"\n\n选择左侧文件后创建新备份目录。";
  }
  DrawTextIn(dc, font_small_, text,
             {detail_x, S(142), content.right - S(36),
              S(268)},
             palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);
  DrawTextIn(dc, font_num_, L"所选大小 " + FormatBytes(selected_bytes),
             {detail_x, S(404), content.right - S(36),
              S(426)},
             palette_.ink2);
  DrawTextIn(dc, font_tiny_,
             restore_mode_
                 ? L"恢复会临时进入维护模式；完成后输入服务自动恢复。"
                 : L"备份目录必须位于 Rime 用户目录之外。",
             {detail_x, S(444), content.right - S(36),
              S(490)},
             palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);
}

void SettingsWindow::DrawAdvanced(HDC dc, const RECT& content) {
  const int left = content.left + S(36);

  const int right = content.right - S(36);
  std::wstring version = u8tow(WEASEL_VERSION);
  DrawTextIn(dc, font_num_, L"版本 " + version + L" │ ENDFIELD IME",
             {left, S(126), right, S(148)}, palette_.ink);
  DrawTextIn(dc, font_tiny_, L"用户数据目录",
             {left, S(156), right, S(174)}, palette_.ink2);
  DrawTextIn(dc, font_tiny_, callbacks_.user_data_dir.wstring(),
             {left, S(176), right, S(196)}, palette_.ink2,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  DrawTextIn(dc, font_small_,
             L"经典设置提供完整样式键与逐项配色编辑。",
             {left, S(366), right, S(414)}, palette_.ink2,
             DT_LEFT | DT_TOP | DT_WORDBREAK);
  DrawTextIn(dc, font_tiny_,
             L"字体：Saira（SIL Open Font License 1.1）随程序以资源嵌入，不安装到系统；"
             L"中文使用 Microsoft YaHei，高对比模式回落系统字体。",
             {left, S(400), right, S(450)}, palette_.ink2,
             DT_LEFT | DT_TOP | DT_WORDBREAK);
  DrawTextIn(dc, font_tiny_,
             L"本设置窗不会改写安装身份；所有写操作都经过部署器互斥、输入服务维护和"
             L"文件校验。",
             {left, S(466), right, S(510)}, palette_.ink2,
             DT_LEFT | DT_TOP | DT_WORDBREAK);
  if (!palette_.high_contrast) {
    HBRUSH accent = CreateSolidBrush(palette_.signal);
    FillRect(dc, &RECT{left, S(522), left + S(3), S(545)},
             accent);
    DeleteObject(accent);
  }
  DrawTextIn(dc, font_tiny_, L"经典设置会打开旧版对话框；主流程不依赖它。",
             {left + S(14), S(520), right, S(548)},
             palette_.ink2);
}

void SettingsWindow::DrawPersonalization(HDC dc, const RECT& content) {
  const int left = content.left + S(36);
  const int right = content.right - S(36);
  const int options_right = left + (right - left) * 55 / 100;
  DrawSection(dc, left, S(99), L"INPUT", L"行内预编辑");
  DrawTextIn(dc, font_tiny_, L"开启后在光标处显示正在输入的编码；选词后提交文字。",
             {left, S(172), options_right, S(202)}, palette_.ink2,
             DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
  DrawSection(dc, left, S(205), L"CANDIDATES", L"候选标记与数量");
  // One swatch per mode: the two accents are independent settings.
  const auto light_rgb = static_cast<unsigned>(appearance_.highlight_rgb);
  const auto dark_rgb = static_cast<unsigned>(appearance_.highlight_rgb_dark);
  const auto draw_swatch = [&](int x, unsigned rgb) {
    const RECT swatch{x, S(290), x + S(28), S(314)};
    HBRUSH brush = CreateSolidBrush(RGB(rgb >> 16, rgb >> 8, rgb));
    FillRect(dc, &swatch, brush);
    DeleteObject(brush);
    brush = CreateSolidBrush(palette_.rule);
    FrameRect(dc, &swatch, brush);
    DeleteObject(brush);
  };
  draw_swatch(left + S(174), light_rgb);
  draw_swatch(left + S(352), dark_rgb);
  wchar_t light_color[12]{};
  swprintf_s(light_color, L"#%06X", light_rgb);
  DrawTextIn(dc, font_num_, light_color,
             {left + S(211), S(287), left + S(346), S(317)}, palette_.ink2);
  wchar_t dark_color[12]{};
  swprintf_s(dark_color, L"#%06X", dark_rgb);
  DrawTextIn(dc, font_num_, dark_color,
             {left + S(389), S(287), options_right, S(317)}, palette_.ink2);
  HBRUSH brush = nullptr;
  DrawTextIn(dc, font_ui_, L"每页候选数", {left, S(340), left + S(132), S(372)},
             palette_.ink);
  DrawTextIn(dc, font_tiny_, L"1–9；0 使用方案设置",
             {left + S(198), S(341), options_right, S(372)}, palette_.ink2);
  DrawTextIn(dc, font_ui_, L"候选词间距", {left, S(378), left + S(132), S(410)},
             palette_.ink);
  DrawTextIn(dc, font_tiny_, L"0–40；默认 10",
             {left + S(198), S(379), options_right, S(410)}, palette_.ink2);
  DrawRule(dc, left, S(420), right, palette_.rule);
  DrawSection(dc, left, S(434), L"TYPEFACE", L"候选字体");
  DrawTextIn(dc, font_small_, candidate_font_label_.empty() ? L"当前：方案默认字体" :
                 L"当前：" + candidate_font_label_,
             {left, S(473), right, S(496)}, palette_.ink2,
             DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
  DrawTextIn(dc, font_tiny_, L"支持 TTF 和 OTF。导入后立即应用，不安装为系统字体。",
             {left, S(542), right, S(568)}, palette_.ink2);
  DrawSection(dc, preview_frame_.left, S(103), L"PREVIEW", L"候选预览");
  FillRect(dc, &preview_frame_, brush_panel_);
  brush = CreateSolidBrush(palette_.rule);
  FrameRect(dc, &preview_frame_, brush);
  DeleteObject(brush);
}

void SettingsWindow::DrawFooter(HDC dc, const RECT& content) {
  const int left = install_picker_ ? footer_.left : content.left + S(36);
  const int right = install_picker_ ? footer_.right : content.right - S(36);
  DrawRule(dc, left, footer_.top, right, palette_.rule);
  std::wstring text = status_;
  if (text.empty() && install_picker_) {
    text = schemas_.empty()
               ? L"没有可用方案可选；安装会沿用现有配置继续完成。"
               : L"单击一行启用或停用方案，至少保留一个。跳过不会改动现有方案，安装会继续完成。";
  }
  if (text.empty()) {
    switch (page_) {
      case SettingsPage::Appearance:
        text = dirty_ ? L"有未保存的外观更改。" : L"更改只影响候选窗；保存后重启输入服务。";
        break;
      case SettingsPage::Schemas:
        text = L"方案启停是设置；应用后才部署。导入压缩包、文件夹或 YAML 都只新增文件，不覆盖已有文件。";
        break;
      case SettingsPage::Dictionary:
        text = L"选择词典后使用右侧工具；所有操作都有结果状态，不静默成功。";
        break;
      case SettingsPage::Backup:
        text = L"备份不含用户词库；恢复只写入所选配置并重新部署。";
        break;
      case SettingsPage::Advanced:
        text = L"高级入口保留旧功能；主流程保持统一外观。";
        break;
      case SettingsPage::Personalization:
        text = dirty_ ? L"有未保存的设置。" : L"保存后应用到输入方案。";
        break;
    }
  }
  if (status_error_) {
    HBRUSH accent = CreateSolidBrush(palette_.signal);
    FillRect(dc, &RECT{left, footer_.top + S(15), left + S(3),
                       footer_.top + S(31)},
             accent);
    DeleteObject(accent);
  }
  DrawTextIn(dc, font_small_, text,
             {left + S(12), footer_.top + S(8),
              right - S(116), footer_.top + S(42)},
             status_error_ ? palette_.ink : palette_.ink2,
             DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS);
  DrawTextIn(dc, font_tiny_,
             install_picker_ ? L"ENDFIELD IME │ 安装" : L"ENDFIELD IME │ 设置",
             {right - S(250), footer_.top + S(10),
              right - S(106), footer_.top + S(28)},
             palette_.ink2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, S(1));
}

void SettingsWindow::DrawEmptyState(HDC dc, const RECT& frame,
                                    const wchar_t* message) {
  DrawTextIn(dc, font_small_, message,
             {frame.left + S(16), frame.top + S(20),
              frame.right - S(16), frame.bottom - S(16)},
             palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);
}

void SettingsWindow::DrawEmptyList(HDC dc, const RECT& frame) {
  DrawRule(dc, frame.left, frame.top, frame.right, palette_.rule);
  DrawRule(dc, frame.left, frame.bottom - 1, frame.right, palette_.rule);
  HPEN pen = CreatePen(PS_SOLID, 1, palette_.rule);
  HGDIOBJ old = SelectObject(dc, pen);
  MoveToEx(dc, frame.left, frame.top, nullptr);
  LineTo(dc, frame.left, frame.bottom);
  MoveToEx(dc, frame.right - 1, frame.top, nullptr);
  LineTo(dc, frame.right - 1, frame.bottom);
  SelectObject(dc, old);
  DeleteObject(pen);
  HWND list = nullptr;
  if (page_ == SettingsPage::Schemas)
    list = controls_.count(kSchemaList) ? controls_[kSchemaList] : nullptr;
  else if (page_ == SettingsPage::Dictionary)
    list = controls_.count(kDictList) ? controls_[kDictList] : nullptr;
  else if (page_ == SettingsPage::Backup)
    list = controls_.count(kBackupList) ? controls_[kBackupList] : nullptr;
  else if (page_ == SettingsPage::Appearance)
    list = controls_.count(kSchemeList) ? controls_[kSchemeList] : nullptr;
  if (!list || IsWindowVisible(list))
    return;
  const wchar_t* empty = L"这里还没有内容。";
  if (page_ == SettingsPage::Schemas)
    empty = L"没有找到输入方案。可从文件夹或单个 YAML 导入。";
  else if (page_ == SettingsPage::Dictionary)
    empty = L"当前没有用户词典；输入后会自动出现在这里。";
  else if (page_ == SettingsPage::Backup)
    empty = restore_mode_ ? L"备份清单没有条目。"
                          : L"用户目录里没有可备份的顶层配置。";
  else if (page_ == SettingsPage::Appearance)
    empty = L"没有可用的预设配色方案。";
  DrawTextIn(dc, font_small_, empty,
             {frame.left + S(16), frame.top + S(16),
              frame.right - S(16), frame.bottom - S(16)},
             palette_.ink2, DT_LEFT | DT_TOP | DT_WORDBREAK);
}

void SettingsWindow::DrawButton(const DRAWITEMSTRUCT* item) {
  HDC dc = item->hDC;
  const RECT rect = item->rcItem;
  const int id = static_cast<int>(item->CtlID);
  FillRect(dc, &rect, brush_paper_);
  const bool hot = hot_[id];
  const bool pressed = (item->itemState & ODS_SELECTED) != 0;
  const bool focused = (item->itemState & ODS_FOCUS) != 0;
  const auto draw_hover = [&](COLORREF base, int cut) {
    FillCut(dc, rect, base, cut, palette_.rule);
    if (!hot || palette_.high_contrast)
      return;
    const bool animate = weasel::EffectiveEndfieldMotion(appearance_.motion) != 0;
    const float progress = animate
        ? (std::min)(1.0f, float(GetTickCount64() - hover_start_[id]) / 180.0f)
        : 1.0f;
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, rect.left, rect.top,
                      rect.left + int((rect.right - rect.left) * weasel::EndfieldMechanicalProgress(progress)),
                      rect.bottom);
    FillCut(dc, rect, palette_.signal, cut);
    RestoreDC(dc, saved);
  };

  if (id >= kNavFirst && id <= kNavLast) {
    FillRect(dc, const_cast<RECT*>(&rect), brush_nav_);
    const int index = id - kNavFirst;
    const bool current = static_cast<int>(page_) == index;
    if (current) {
      FillCut(dc, rect, palette_.high_contrast
                            ? GetSysColor(COLOR_HIGHLIGHT)
                            : palette_.signal,
              S(7));
    } else if (hot) {
      HBRUSH hover = CreateSolidBrush(palette_.navHover);
      FillRect(dc, const_cast<RECT*>(&rect), hover);
      DeleteObject(hover);
    }
    const COLORREF ink = current
                             ? (palette_.high_contrast
                                    ? GetSysColor(COLOR_HIGHLIGHTTEXT)
                                    : palette_.onSignal)
                             : palette_.navText;
    const COLORREF muted = current ? ink : palette_.navMuted;
    DrawTextIn(dc, font_num_, kNavs[index].number,
               {rect.left + S(16), rect.top + S(12),
                rect.left + S(42), rect.top + S(52)},
               muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE, S(1));
    DrawTextIn(dc, font_nav_en_, kNavs[index].english,
               {rect.left + S(46), rect.top + S(10),
                rect.right - S(10), rect.top + S(28)},
               muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE, S(1));
    DrawTextIn(dc, font_nav_cn_, kNavs[index].chinese,
               {rect.left + S(46), rect.top + S(28),
                rect.right - S(18), rect.top + S(54)},
               ink);
    if (focused)
      DrawFocus(dc, rect);
    return;
  }

  const bool segment = (id >= kThemeEndfield && id <= kThemeClassic) ||
                       (id >= kColorSystem && id <= kColorDark) ||
                       (id >= kSchemeTargetLight && id <= kSchemeTargetDark) ||
                       (id >= kLayoutInherit && id <= kLayoutVerticalText) ||
                       (id >= kMotionOff && id <= kMotionFull);
  const bool toggle = id == kFullscreen || id == kInheritFont ||
                      id == kContours || id == kInlinePreedit ||
                      id == kTextHighlight;
  const bool primary = id == kSaveAppearance || id == kSavePersonalization ||
                       id == kSchemaApply ||
                       id == kBackupCreate || id == kBackupRestore ||
                       id == kDictBackup;
  const bool checked = SendMessageW(item->hwndItem, BM_GETCHECK, 0, 0) ==
                       BST_CHECKED;

  if (toggle) {
    FillRect(dc, const_cast<RECT*>(&rect), brush_paper_);
    RECT box = {rect.left + S(2), rect.top + (rect.bottom - rect.top - S(16)) / 2,
                rect.left + S(18),
                rect.top + (rect.bottom - rect.top + S(16)) / 2};
    DrawCheck(dc, box, checked);
    DrawTextIn(dc, font_small_, WindowText(item->hwndItem),
               {box.right + S(8), rect.top, rect.right - S(6),
                rect.bottom},
               palette_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (focused)
      DrawFocus(dc, rect);
    return;
  }

  if (segment) {
    if (checked) {
      FillCut(dc, rect, palette_.ink, S(5));
    } else {
      draw_hover(palette_.panel, S(5));
    }
    DrawTextIn(dc, font_small_, WindowText(item->hwndItem),
               {rect.left + S(10), rect.top, rect.right - S(10),
                rect.bottom},
               checked ? palette_.paper : (hot ? palette_.onSignal : palette_.ink),
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (focused)
      DrawFocus(dc, rect);
    return;
  }

  if (primary) {
    const bool accent = hot || focused || pressed;
    FillCut(dc, rect, accent ? palette_.signal : palette_.ink, S(7));
    DrawTextIn(dc, font_ui_bold_, WindowText(item->hwndItem),
               {rect.left + S(12), rect.top, rect.right - S(12),
                rect.bottom},
               accent ? palette_.onSignal : palette_.paper,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (focused)
      DrawFocus(dc, rect);
    return;
  }

  draw_hover(palette_.panel, S(6));
  DrawTextIn(dc, font_small_, WindowText(item->hwndItem),
             {rect.left + S(10), rect.top, rect.right - S(10),
              rect.bottom},
             hot ? palette_.onSignal : palette_.ink,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  if (focused)
    DrawFocus(dc, rect);
}

void SettingsWindow::DrawListItem(const DRAWITEMSTRUCT* item) {
  if (item->itemID == static_cast<UINT>(-1))
    return;
  HDC dc = item->hDC;
  const RECT rect = item->rcItem;
  const bool selected = (item->itemState & ODS_SELECTED) != 0;
  FillRect(dc, const_cast<RECT*>(&rect),
           selected ? brush_chip_ : brush_panel_);
  if (item->itemState & ODS_FOCUS)
    DrawFocusRect(dc, &rect);
  const int index = static_cast<int>(item->itemID);
  const int left = rect.left + S(12);

  const auto checkbox = [&](bool checked, int x) {
    RECT box = {x, rect.top + (rect.bottom - rect.top - S(16)) / 2,
                x + S(16),
                rect.top + (rect.bottom - rect.top + S(16)) / 2};
    DrawCheck(dc, box, checked);
    return box.right;
  };

  if (item->CtlID == kSchemeList) {
    if (index < 0 || index >= static_cast<int>(schemes_.size()))
      return;
    const auto& scheme = schemes_[index];
    const bool active = (scheme_target_dark_ ? dark_scheme_ : light_scheme_) ==
                        scheme.color_scheme_id;
    if (active) {
      HBRUSH accent = CreateSolidBrush(palette_.signal);
      FillRect(dc, &RECT{rect.left, rect.top, rect.left + S(3),
                         rect.bottom},
               accent);
      DeleteObject(accent);
    }
    DrawTextIn(dc, font_small_, u8tow(scheme.name.empty() ? scheme.color_scheme_id
                                                          : scheme.name),
               {left + S(4), rect.top, rect.right - S(70),
                rect.bottom},
               selected ? palette_.ink : palette_.ink,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTextIn(dc, font_tiny_, scheme.author.empty() ? L"" : u8tow(scheme.author),
               {rect.right - S(140), rect.top, rect.right - S(8),
                rect.bottom},
               palette_.ink2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE |
                                  DT_END_ELLIPSIS);
    if (active) {
      DrawTextIn(dc, font_tiny_, L"当前",
                 {rect.right - S(44), rect.top, rect.right - S(8),
                  rect.bottom},
                 palette_.ink, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
    return;
  }

  if (item->CtlID == kSchemaList) {
    if (index < 0 || index >= static_cast<int>(schemas_.size()))
      return;
    const auto& schema = schemas_[index];
    const int after = checkbox(schema.selected, left);
    DrawTextIn(dc, font_num_, L"0" + std::to_wstring(index + 1),
               {after + S(10), rect.top + S(4), after + S(44),
                rect.top + S(24)},
               palette_.ink2);
    DrawTextIn(dc, font_ui_bold_, schema.name,
               {after + S(50), rect.top + S(4),
                rect.right - S(90), rect.top + S(28)},
               palette_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                 DT_END_ELLIPSIS);
    DrawTextIn(dc, font_num_, u8tow(schema.id),
               {after + S(50), rect.top + S(28),
                rect.right - S(90), rect.bottom - S(3)},
               palette_.ink2, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                  DT_END_ELLIPSIS);
    if (!schema.author.empty())
      DrawTextIn(dc, font_tiny_, schema.author,
                 {rect.right - S(90), rect.top + S(6),
                  rect.right - S(10), rect.top + S(26)},
                 palette_.ink2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE |
                                    DT_END_ELLIPSIS);
    return;
  }

  if (item->CtlID == kDictList) {
    if (index < 0 || index >= static_cast<int>(dictionaries_.size()))
      return;
    DrawTextIn(dc, font_num_, L"0" + std::to_wstring(index + 1),
               {left, rect.top, left + S(34), rect.bottom},
               palette_.ink2);
    DrawTextIn(dc, font_ui_, dictionaries_[index].name,
               {left + S(42), rect.top, rect.right - S(16),
                rect.bottom},
               palette_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                 DT_END_ELLIPSIS);
    return;
  }

  if (item->CtlID == kBackupList) {
    const auto& source = restore_mode_ ? manifest_items_ : backup_files_;
    if (index < 0 || index >= static_cast<int>(source.size()))
      return;
    const int after = checkbox(selected, left);
    DrawTextIn(dc, font_num_, L"0" + std::to_wstring(index + 1),
               {after + S(10), rect.top, after + S(40),
                rect.bottom},
               palette_.ink2);
    DrawTextIn(dc, font_ui_, source[index].name,
               {after + S(44), rect.top, rect.right - S(90),
                rect.bottom},
               palette_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                 DT_END_ELLIPSIS);
    if (!restore_mode_) {
      DrawTextIn(dc, font_num_, FormatBytes(source[index].size),
                 {rect.right - S(88), rect.top, rect.right - S(10),
                  rect.bottom},
                 palette_.ink2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
    return;
  }
}

bool SettingsWindow::OnDrawItem(const DRAWITEMSTRUCT* item) {
  if (!item)
    return false;
  if (item->CtlType == ODT_BUTTON) {
    DrawButton(item);
    return true;
  }
  if (item->CtlType == ODT_LISTBOX) {
    DrawListItem(item);
    return true;
  }
  return false;
}

HBRUSH SettingsWindow::OnCtlColor(HDC dc) {
  SetTextColor(dc, palette_.ink);
  SetBkColor(dc, palette_.panel);
  SetBkMode(dc, OPAQUE);
  return brush_panel_;
}

// ---------------------------------------------------------------------------
// Utility

HFONT SettingsWindow::FontFor(HFONT font) const {
  if (palette_.high_contrast)
    return static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
  return font;
}

const ColorSchemeInfo* SettingsWindow::FindScheme(const std::string& id) const {
  for (const auto& scheme : schemes_) {
    if (scheme.color_scheme_id == id)
      return &scheme;
  }
  return nullptr;
}

void SettingsWindow::SetStatus(std::wstring text, bool error) {
  status_ = std::move(text);
  status_error_ = error;
  InvalidateRect(dialog_, nullptr, FALSE);
}

DeployProgressTheme SettingsWindow::DeployTheme() const {
  DeployProgressTheme theme;
  theme.paper = palette_.paper;
  theme.panel = palette_.panel;
  theme.ink = palette_.ink;
  theme.ink2 = palette_.ink2;
  theme.rule = palette_.rule;
  theme.chip = palette_.chip;
  theme.signal = palette_.signal;
  theme.onSignal = palette_.onSignal;
  theme.latin_face = saira_face_;
  theme.dpi = static_cast<UINT>(dpi_);
  theme.dark = palette_.dark;
  theme.high_contrast = palette_.high_contrast;
  theme.animate =
      weasel::EffectiveEndfieldMotion(appearance_.motion) !=
          weasel::kEndfieldMotionOff &&
      !palette_.high_contrast;
  return theme;
}

bool SettingsWindow::BeginBusy(const std::wstring& text) {
  if (busy_)
    return false;
  busy_ = true;
  status_ = text;
  status_error_ = false;
  InvalidateRect(dialog_, nullptr, FALSE);
  UpdateWindow(dialog_);
  return true;
}

void SettingsWindow::EndBusy() {
  busy_ = false;
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::OnMinMaxInfo(MINMAXINFO* info) {
  if (!info)
    return;
  MONITORINFO monitor{sizeof(MONITORINFO)};
  if (!GetMonitorInfoW(MonitorFromWindow(dialog_, MONITOR_DEFAULTTOPRIMARY),
                       &monitor))
    return;
  const int work_width =
      MulDiv(monitor.rcWork.right - monitor.rcWork.left, 96, dpi_) - 24;
  const int work_height =
      MulDiv(monitor.rcWork.bottom - monitor.rcWork.top, 96, dpi_) - 24;
  const int min_width = (std::max)(640, (std::min)(kMinWidth, work_width));
  const int min_height = (std::max)(440, (std::min)(kMinHeight, work_height));
  RECT wanted = {0, 0, S(min_width), S(min_height)};
  AdjustWindowRectEx(&wanted, kDialogStyle, FALSE, 0);
  info->ptMinTrackSize.x = wanted.right - wanted.left;
  info->ptMinTrackSize.y = wanted.bottom - wanted.top;
}

void SettingsWindow::OnDpiChanged(int dpi, const RECT* suggested) {
  if (!dpi)
    dpi = 96;
  dpi_ = dpi;
  if (suggested)
    SetWindowPos(dialog_, nullptr, suggested->left, suggested->top,
                 suggested->right - suggested->left,
                 suggested->bottom - suggested->top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
  UpdateLayoutScale();
  CreateFonts();
  RecreateBrushes();
  Layout();
  ApplyListTheme();
  UpdatePreview();
  InvalidateRect(dialog_, nullptr, FALSE);
}

void SettingsWindow::UpdateLayoutScale() {
  if (!dialog_)
    return;
  RECT client{};
  if (!GetClientRect(dialog_, &client) || client.right <= 0 || client.bottom <= 0)
    return;
  const double available_width = client.right * 96.0 / dpi_;
  const double available_height = client.bottom * 96.0 / dpi_;
  double scale = (std::min)(1.0, (std::min)(available_width / kBaseWidth,
                                           available_height / kBaseHeight));
  scale = (std::max)(0.55, scale);
  scale_ = scale;
}

void SettingsWindow::CenterWindow(HWND window, HWND owner) {
  if (!window)
    return;
  MONITORINFO monitor{sizeof(MONITORINFO)};
  const HMONITOR monitor_handle =
      MonitorFromWindow(owner ? owner : window, MONITOR_DEFAULTTOPRIMARY);
  if (!GetMonitorInfoW(monitor_handle, &monitor))
    return;
  RECT desired{0, 0, S(kBaseWidth), S(kBaseHeight)};
  AdjustWindowRectEx(&desired, kDialogStyle, FALSE, 0);
  int width = desired.right - desired.left;
  int height = desired.bottom - desired.top;
  width = (std::min)(width, int(monitor.rcWork.right - monitor.rcWork.left) - 16);
  height = (std::min)(height, int(monitor.rcWork.bottom - monitor.rcWork.top) - 16);
  const int x = (std::max)(monitor.rcWork.left,
                           monitor.rcWork.left +
                               (monitor.rcWork.right - monitor.rcWork.left -
                                width) /
                                   2);
  const int y = (std::max)(monitor.rcWork.top,
                           monitor.rcWork.top +
                               (monitor.rcWork.bottom - monitor.rcWork.top -
                                height) /
                                   2);
  SetWindowPos(window, nullptr, x, y, width, height,
               SWP_NOZORDER | SWP_NOACTIVATE);
}

void SettingsWindow::OnSystemAppearanceChanged() {
  const bool before = palette_.dark;
  const bool high_before = palette_.high_contrast;
  InitPalette();
  if (palette_.dark != before || palette_.high_contrast != high_before) {
    RecreateBrushes();
    ApplyWindowTheme();
    ApplyListTheme();
    Layout();
    UpdatePreview();
    InvalidateRect(dialog_, nullptr, FALSE);
  }
}

void SettingsWindow::RequestClose() {
  if (busy_)
    return;
  if (install_picker_) {
    // The installer has already copied files at this point. Skipping the
    // picker still completes the installation with the existing (or bundled
    // default) schemes, so the input method is never left half configured.
    if (MessageBoxW(dialog_,
                    L"跳过方案选择？安装会继续完成，并沿用现有的输入方案；"
                    L"之后可在任意文本框中按 F4 随时切换。",
                    L"EndfieldIME 安装",
                    MB_YESNO | MB_DEFBUTTON1 | MB_ICONQUESTION) != IDYES)
      return;
    if (install_selection_)
      install_selection_->clear();
    if (preview_)
      preview_->Hide();
    EndDialog(dialog_, IDCANCEL);
    return;
  }
  if (dirty_) {
    if (MessageBoxW(dialog_,
                    L"有未保存的外观更改。关闭后不会保存这些更改。",
                    L"放弃未保存的更改？",
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
      return;
  }
  if (preview_)
    preview_->Hide();
  EndDialog(dialog_, IDCANCEL);
}

LRESULT CALLBACK SettingsWindow::ButtonSubclass(HWND window,
                                                 UINT message,
                                                 WPARAM wparam,
                                                 LPARAM lparam,
                                                 UINT_PTR id,
                                                 DWORD_PTR ref) {
  auto* self = reinterpret_cast<SettingsWindow*>(ref);
  if (message == BM_SETCHECK) {
    self->checked_[static_cast<int>(id)] = wparam == BST_CHECKED;
    InvalidateRect(window, nullptr, FALSE);
    return 0;
  }
  if (message == BM_GETCHECK)
    return self->checked_[static_cast<int>(id)] ? BST_CHECKED : BST_UNCHECKED;
  if (message == WM_MOUSEMOVE) {
    if (!self->hot_[static_cast<int>(id)]) {
      self->hot_[static_cast<int>(id)] = true;
      self->hover_start_[static_cast<int>(id)] = GetTickCount64();
      if (weasel::EffectiveEndfieldMotion(self->appearance_.motion) &&
          !self->palette_.high_contrast)
        SetTimer(window, 1, 16, nullptr);
      TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, window, 0};
      TrackMouseEvent(&track);
      InvalidateRect(window, nullptr, FALSE);
    }
  } else if (message == WM_MOUSELEAVE) {
    self->hot_[static_cast<int>(id)] = false;
    InvalidateRect(window, nullptr, FALSE);
    KillTimer(window, 1);
  } else if (message == WM_TIMER && wparam == 1) {
    InvalidateRect(window, nullptr, FALSE);
    if (GetTickCount64() - self->hover_start_[static_cast<int>(id)] >= 180 ||
        !weasel::EffectiveEndfieldMotion(self->appearance_.motion))
      KillTimer(window, 1);
    return 0;
  } else if (message == WM_NCDESTROY) {
    KillTimer(window, 1);
    RemoveWindowSubclass(window, ButtonSubclass, id);
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

LRESULT CALLBACK SettingsWindow::ListSubclass(HWND window,
                                               UINT message,
                                               WPARAM wparam,
                                               LPARAM lparam,
                                               UINT_PTR id,
                                               DWORD_PTR ref) {
  auto* self = reinterpret_cast<SettingsWindow*>(ref);
  if (id == kSchemaList) {
    if (message == WM_LBUTTONDOWN) {
      // Toggle before the list box's default handler runs. That handler can
      // keep the mouse captured until button-up, so a toggle placed after it
      // is delayed by the nested capture loop; on a drag it can land on a
      // different row than the one the user pressed.
      self->OnSchemaListClick(window, lparam);
      return DefSubclassProc(window, message, wparam, lparam);
    }
    if (message == WM_LBUTTONDBLCLK) {
      // A double click is down, up, dblclk, up. The first down already
      // toggled the row; swallow only the second toggle so a double click
      // nets one change instead of two.
      return DefSubclassProc(window, message, wparam, lparam);
    }
    if (message == WM_KEYDOWN && wparam == VK_SPACE) {
      self->ToggleSchemaSelection(static_cast<int>(
          SendMessageW(window, LB_GETCURSEL, 0, 0)));
      return 0;
    }
    if (message == WM_NCDESTROY)
      RemoveWindowSubclass(window, ListSubclass, id);
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

}  // namespace

void DeployProgressSession::Stage(const std::wstring& text, int index, int total) {
  DeployPublish(state_, text, index, total, false, L"");
}

void DeployProgressSession::Fail(const std::wstring& detail) {
  DeployPublish(state_, L"部署失败", 0, 0, true, detail);
}

DeployProgressTheme CurrentDeployProgressTheme() {
  DeployProgressTheme theme;
  theme.dpi = 96;
  const auto appearance = weasel::LoadEndfieldAppearance();
  bool dark = SystemDarkMode();
  const wchar_t* forced = _wgetenv(L"ENDFIELD_SETTINGS_THEME");
  if (forced && _wcsicmp(forced, L"light") == 0)
    dark = false;
  else if (forced && _wcsicmp(forced, L"dark") == 0)
    dark = true;
  else if (appearance.theme == 1)
    dark = appearance.color_mode == 2 ||
           (appearance.color_mode == 0 && dark);
  theme.dark = dark;
  theme.high_contrast = weasel::EndfieldHighContrast();
  if (theme.high_contrast) {
    theme.paper = GetSysColor(COLOR_WINDOW);
    theme.panel = GetSysColor(COLOR_WINDOW);
    theme.ink = GetSysColor(COLOR_WINDOWTEXT);
    theme.ink2 = GetSysColor(COLOR_GRAYTEXT);
    theme.rule = GetSysColor(COLOR_BTNSHADOW);
    theme.chip = GetSysColor(COLOR_BTNFACE);
    theme.signal = GetSysColor(COLOR_HIGHLIGHT);
    theme.onSignal = GetSysColor(COLOR_HIGHLIGHTTEXT);
  } else if (dark) {
    theme.paper = RGB(0x19, 0x19, 0x19);
    theme.panel = RGB(0x22, 0x22, 0x22);
    theme.ink = RGB(0xed, 0xed, 0xed);
    theme.ink2 = RGB(0xa3, 0xa3, 0xa3);
    theme.rule = RGB(0x35, 0x35, 0x35);
    theme.chip = RGB(0x2e, 0x2e, 0x2e);
  }
  theme.animate =
      weasel::EffectiveEndfieldMotion(appearance.motion) !=
          weasel::kEndfieldMotionOff &&
      !theme.high_contrast;
  return theme;
}

int RunWithDeployProgress(
    HWND owner,
    const DeployProgressTheme& theme,
    const std::wstring& heading,
    const std::function<int(DeployProgressSession&)>& work) {
  auto state = std::make_shared<DeployProgressSession::State>();
  state->theme = theme;
  state->theme.latin_face = DeployResolveLatinFace(theme.latin_face);
  state->heading = heading;
  state->stage_text = L"正在准备部署";
  state->started = GetTickCount64();
  // The owner is used only to pick a position: it is never handed to
  // CreateWindowExW, because the owner lives on this (deployment) thread and
  // will not pump messages until the deployment finishes.
  const UINT dpi =
      theme.dpi ? theme.dpi : (owner ? WindowDpi(owner) : 96);
  state->theme.dpi = dpi;
  state->bounds = DeployBounds(owner, dpi);
  state->ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  try {
    state->thread = std::thread(DeployRunThread, state);
  } catch (...) {
    // No window thread: the deployment still runs and reports nowhere.
  }
  if (state->thread.joinable() && state->ready) {
    // The window thread signals readiness on every path, including a failed
    // CreateWindowExW, so this wait is bounded and cannot hide a deadlock.
    // On timeout the deployment still proceeds windowless rather than stall;
    // the shared window handle is left to the thread that owns it.
    WaitForSingleObject(state->ready, 5000);
  }

  DeployProgressSession session;
  session.state_ = state;
  DeployStageScope stages([state](DeployStage stage) {
    int index = 0;
    const std::wstring text = DeployStageLabel(stage, &index);
    DeployPublish(state, text, index, kDeployStageTotal, false, L"");
  });
  int result = 1;
  try {
    result = work(session);
  } catch (...) {
    DeployClose(state);
    throw;
  }
  DeployClose(state);
  return result;
}

INT_PTR ShowEndfieldSettings(HWND owner,
                             const ManagementCenterCallbacks& callbacks,
                             SettingsPage initial_page) {
  SettingsWindow window(owner, callbacks, initial_page);
  return window.DoModal();
}

INT_PTR ShowEndfieldInstallPicker(HWND owner,
                                  const ManagementCenterCallbacks& callbacks,
                                  std::vector<std::string>* selected) {
  SettingsWindow window(owner, callbacks, SettingsPage::Schemas, true, selected);
  return window.DoModal();
}

}  // namespace weasel::deployer
