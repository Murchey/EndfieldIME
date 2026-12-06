#pragma once
#ifndef ENDFIELD_INPUT_STATS_WINDOW_H
#define ENDFIELD_INPUT_STATS_WINDOW_H

// Native, read-only input statistics dialog for EndfieldIME.
//
// The dialog owns an explicit user data directory supplied by the caller. It
// never reads committed text: EndfieldInputStats.h exposes only aggregate
// counts and durations. Construction performs one read-only Load; the refresh
// command performs another read-only Load followed by Snapshot. This header
// never calls Flush, never creates the lock file, and never writes a statistics
// file, so inspecting statistics cannot mutate or reveal typed text.
//
// The window is header-only so WeaselDeployer can wire /statistics without a
// separate translation unit or project change. It uses only Win32/GDI, common
// controls, and the aggregate API in EndfieldInputStats.h.
//
// ShowInputStatsWindow returns 0 after the dialog was shown and closed, or 1
// when the native window could not be created.

#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>

#include <EndfieldInputStats.h>
#include "resource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")

namespace weasel::deployer {
namespace input_stats_window {

using namespace weasel::endfield;

inline constexpr wchar_t kWindowTitle[] = L"EndfieldIME | 输入统计";

inline constexpr int kBaseWidth = 1040;
inline constexpr int kBaseHeight = 760;
inline constexpr int kMinWidth = 840;
inline constexpr int kMinHeight = 600;

inline constexpr int kRefreshId = 1001;
inline constexpr int kListId = 1002;
inline constexpr int kCloseId = IDOK;

inline constexpr DWORD kDialogStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU |
                               WS_THICKFRAME | WS_CLIPCHILDREN |
                               DS_SETFONT | DS_MODALFRAME;

inline constexpr wchar_t kUiFontName[] = L"Microsoft YaHei UI";
inline constexpr wchar_t kNumFontName[] = L"Bahnschrift";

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
  bool dark = false;
  bool high_contrast = false;
};

inline COLORREF Blend(COLORREF left, COLORREF right, double amount) {
  const auto mix = [amount](int a, int b) {
    return static_cast<int>(std::lround(a * (1.0 - amount) + b * amount));
  };
  return RGB(mix(GetRValue(left), GetRValue(right)),
             mix(GetGValue(left), GetGValue(right)),
             mix(GetBValue(left), GetBValue(right)));
}

inline UINT WindowDpi(HWND window) {
  using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
  static auto get_dpi = reinterpret_cast<GetDpiForWindowFn>(
      GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
  if (get_dpi) {
    const UINT dpi = get_dpi(window);
    if (dpi)
      return dpi;
  }
  HDC dc = GetDC(window);
  const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
  if (dc)
    ReleaseDC(window, dc);
  return dpi > 0 ? static_cast<UINT>(dpi) : 96;
}

inline bool SystemDarkMode() {
  DWORD value = 0;
  DWORD size = sizeof(value);
  const LSTATUS status = RegGetValueW(
      HKEY_CURRENT_USER,
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
      L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
  return status == ERROR_SUCCESS && value == 0;
}

inline bool SystemHighContrast() {
  HIGHCONTRASTW contrast{};
  contrast.cbSize = sizeof(contrast);
  if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast,
                             0))
    return false;
  return (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

inline int ForcedTheme() {
  for (const wchar_t* name :
       {L"ENDFIELD_STATS_THEME", L"ENDFIELD_SETTINGS_THEME"}) {
    const wchar_t* value = _wgetenv(name);
    if (!value)
      continue;
    if (_wcsicmp(value, L"dark") == 0)
      return 2;
    if (_wcsicmp(value, L"light") == 0)
      return 1;
  }
  return 0;
}

inline std::wstring WindowText(HWND window) {
  const int length = GetWindowTextLengthW(window);
  std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
  if (length > 0)
    GetWindowTextW(window, text.data(), length + 1);
  text.resize(static_cast<std::size_t>(length));
  return text;
}

inline std::string CurrentLocalDay() {
  SYSTEMTIME time{};
  GetLocalTime(&time);
  char buffer[16] = {};
  snprintf(buffer, sizeof(buffer), "%04u-%02u-%02u", time.wYear, time.wMonth,
           time.wDay);
  return buffer;
}

inline std::wstring Widen(const std::string& text) {
  return std::wstring(text.begin(), text.end());
}

inline std::wstring GroupThousands(const std::wstring& digits) {
  std::wstring grouped;
  grouped.reserve(digits.size() + digits.size() / 3 + 1);
  const int length = static_cast<int>(digits.size());
  for (int index = 0; index < length; ++index) {
    if (index > 0 && (length - index) % 3 == 0)
      grouped.push_back(L',');
    grouped.push_back(digits[static_cast<std::size_t>(index)]);
  }
  return grouped;
}

inline std::wstring FormatCount(std::uint64_t value) {
  return GroupThousands(std::to_wstring(value));
}

inline std::wstring FormatDecimal(double value, int precision) {
  wchar_t buffer[64] = {};
  if (precision < 0)
    precision = 0;
  if (precision > 6)
    precision = 6;
  swprintf_s(buffer, L"%.*f", precision, value);
  std::wstring text = buffer;
  const auto dot = text.find(L'.');
  if (dot == std::wstring::npos)
    return GroupThousands(text);
  return GroupThousands(text.substr(0, dot)) + text.substr(dot);
}

inline std::wstring FormatPercent(const InputStatsSummary& summary) {
  if (summary.processed_keydowns == 0)
    return L"—";
  return FormatDecimal(InputStatsDeleteKeyRatio(summary) * 100.0, 1) + L"%";
}

inline bool HasMetrics(const InputStatsSummary& summary) {
  return InputStatsInputCharacters(summary) != 0 ||
         summary.processed_keydowns != 0 ||
         summary.active_milliseconds != 0 ||
         summary.peak_characters_per_minute != 0;
}

struct TableColumns {
  int no = 0;
  int date = 0;
  int chars = 0;
  int peak = 0;
  int average = 0;
  int right = 0;
};

inline TableColumns ComputeColumns(const RECT& rect) {
  const int width = (std::max)(1, static_cast<int>(rect.right - rect.left));
  TableColumns columns;
  columns.no = rect.left + (std::max)(32, width * 4 / 100);
  columns.date = columns.no + (std::max)(128, width * 18 / 100);
  columns.chars = columns.date + (std::max)(112, width * 17 / 100);
  columns.peak = columns.chars + (std::max)(104, width * 16 / 100);
  columns.average = columns.peak + (std::max)(104, width * 16 / 100);
  columns.right = rect.right;
  return columns;
}

class StatsWindow {
 public:
  StatsWindow(HWND owner, std::filesystem::path user_data_dir)
      : owner_(owner), user_data_dir_(std::move(user_data_dir)) {}

  ~StatsWindow() {
    DestroyFonts();
    DestroyBrushes();
  }

  int DoModal() {
    BuildTemplate();
    dialog_ = CreateDialogIndirectParamW(
        GetModuleHandleW(nullptr),
        reinterpret_cast<const DLGTEMPLATE*>(template_.data()), owner_, Proc,
        reinterpret_cast<LPARAM>(this));
    if (!dialog_)
      return 1;

    if (owner_)
      EnableWindow(owner_, FALSE);
    ShowWindow(dialog_, SW_SHOW);
    UpdateWindow(dialog_);
    SetForegroundWindow(dialog_);

    ACCEL accelerators[3] = {};
    accelerators[0].fVirt = FVIRTKEY;
    accelerators[0].key = VK_F5;
    accelerators[0].cmd = kRefreshId;
    accelerators[1].fVirt = FVIRTKEY | FCONTROL;
    accelerators[1].key = L'R';
    accelerators[1].cmd = kRefreshId;
    accelerators[2].fVirt = FVIRTKEY;
    accelerators[2].key = VK_ESCAPE;
    accelerators[2].cmd = IDCANCEL;
    HACCEL table = CreateAcceleratorTableW(accelerators, 3);

    MSG message{};
    while (dialog_ && IsWindow(dialog_) && GetMessageW(&message, nullptr, 0, 0) >
                                                  0) {
      if (table && TranslateAcceleratorW(dialog_, table, &message))
        continue;
      if (!IsDialogMessageW(dialog_, &message)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
      }
    }
    if (table)
      DestroyAcceleratorTable(table);

    if (dialog_ && IsWindow(dialog_))
      DestroyWindow(dialog_);
    dialog_ = nullptr;

    if (owner_) {
      EnableWindow(owner_, TRUE);
      SetForegroundWindow(owner_);
    }
    return result_;
  }

 private:
  static INT_PTR CALLBACK Proc(HWND dialog, UINT message, WPARAM wparam,
                               LPARAM lparam) {
    auto* self = reinterpret_cast<StatsWindow*>(
        GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
      self = reinterpret_cast<StatsWindow*>(lparam);
      SetWindowLongPtrW(dialog, DWLP_USER,
                        reinterpret_cast<LONG_PTR>(self));
      self->dialog_ = dialog;
      self->Init();
      return TRUE;
    }
    if (!self)
      return FALSE;
    switch (message) {
      case WM_APP + 143:
        ShowWindow(dialog, IsIconic(dialog) ? SW_RESTORE : SW_SHOW);
        SetWindowPos(dialog, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(dialog);
        return TRUE;
      case WM_COMMAND:
        return self->OnCommand(LOWORD(wparam), HIWORD(wparam));
      case WM_KEYDOWN:
        if (wparam == VK_F5 ||
            (wparam == L'R' && GetKeyState(VK_CONTROL) < 0)) {
          self->RefreshStats();
          return TRUE;
        }
        if (wparam == VK_ESCAPE) {
          self->RequestClose();
          return TRUE;
        }
        return FALSE;
      case WM_PAINT:
        self->OnPaint();
        return TRUE;
      case WM_PRINT:
        self->OnPrint(reinterpret_cast<HDC>(wparam));
        return TRUE;
      case WM_PRINTCLIENT:
        self->OnPrintClient(reinterpret_cast<HDC>(wparam));
        return TRUE;
      case WM_ERASEBKGND:
        return TRUE;
      case WM_DRAWITEM:
        return self->OnDrawItem(
            reinterpret_cast<const DRAWITEMSTRUCT*>(lparam));
      case WM_CTLCOLORLISTBOX:
      case WM_CTLCOLORSTATIC:
      case WM_CTLCOLORBTN:
        return reinterpret_cast<INT_PTR>(
            self->OnCtlColor(reinterpret_cast<HDC>(wparam)));
      case WM_SIZE:
        self->OnSize();
        return TRUE;
      case WM_GETMINMAXINFO:
        self->OnMinMaxInfo(reinterpret_cast<MINMAXINFO*>(lparam));
        return TRUE;
      case WM_DPICHANGED:
        self->OnDpiChanged(HIWORD(wparam),
                           reinterpret_cast<const RECT*>(lparam));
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
    const std::size_t offset = bytes.size();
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
    dialog.style = kDialogStyle;
    dialog.cdit = 0;
    dialog.cx = 620;
    dialog.cy = 430;
    template_.resize(sizeof(dialog));
    std::memcpy(template_.data(), &dialog, sizeof(dialog));
    AppendWord(template_, 0);
    AppendWord(template_, 0);
    AppendWide(template_, kWindowTitle);
    AppendWord(template_, 9);
    AppendWide(template_, kUiFontName);
    AlignDword(template_);
  }

  int S(int value) const {
    return MulDiv(static_cast<int>(std::lround(value * scale_)), dpi_, 96);
  }

  void Init() {
    dpi_ = WindowDpi(dialog_);
    forced_theme_ = ForcedTheme();
    SetWindowTextW(dialog_, kWindowTitle);
    const HINSTANCE module = GetModuleHandleW(nullptr);
    SendMessageW(dialog_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(
        LoadImageW(module, MAKEINTRESOURCEW(IDI_DEPLOY), IMAGE_ICON,
                   GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED)));
    SendMessageW(dialog_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(
        LoadImageW(module, MAKEINTRESOURCEW(IDI_DEPLOY), IMAGE_ICON,
                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED)));

    InitPalette();
    CenterWindow(dialog_, owner_);
    UpdateLayoutScale();
    CreateFonts();
    RecreateBrushes();
    CreateControls();
    ApplyWindowTheme();
    ApplyListTheme();
    RefreshStats();
    Layout();
    if (list_)
      SetFocus(list_);
    ready_ = true;
  }

  void OnDestroy() {
    dialog_ = nullptr;
  }

  void RequestClose() {
    if (dialog_)
      DestroyWindow(dialog_);
  }

  void OnPaint() {
    PAINTSTRUCT paint{};
    HDC target = BeginPaint(dialog_, &paint);
    RECT rect{};
    GetClientRect(dialog_, &rect);
    OnPaintTo(target, rect);
    EndPaint(dialog_, &paint);
  }

  void OnPaintTo(HDC target, const RECT& rect) {
    const int width = (std::max)(1, static_cast<int>(rect.right));
    const int height = (std::max)(1, static_cast<int>(rect.bottom));
    HDC memory = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
    if (!memory || !bitmap) {
      if (bitmap)
        DeleteObject(bitmap);
      if (memory)
        DeleteDC(memory);
      PaintContent(target, rect);
      return;
    }
    HGDIOBJ old_bitmap = SelectObject(memory, bitmap);
    PaintContent(memory, rect);
    BitBlt(target, 0, 0, width, height, memory, 0, 0, SRCCOPY);
    SelectObject(memory, old_bitmap);
    DeleteObject(bitmap);
    DeleteDC(memory);
  }

  void OnPrintClient(HDC dc) {
    RECT client{};
    GetClientRect(dialog_, &client);
    PaintContent(dc, client);
  }

  void OnPrint(HDC dc) {
    RECT window{};
    RECT client{};
    GetWindowRect(dialog_, &window);
    GetClientRect(dialog_, &client);
    POINT origin{0, 0};
    ClientToScreen(dialog_, &origin);
    const int offset_x = origin.x - window.left;
    const int offset_y = origin.y - window.top;
    HBRUSH paper = CreateSolidBrush(palette_.paper);
    FillRect(dc, &window, paper);
    DeleteObject(paper);
    const int saved = SaveDC(dc);
    SetViewportOrgEx(dc, offset_x, offset_y, nullptr);
    IntersectClipRect(dc, 0, 0, client.right, client.bottom);
    PaintContent(dc, client);
    RestoreDC(dc, saved);
  }

  void PaintContent(HDC dc, const RECT& rect) {
    FillRect(dc, &rect, brush_paper_);
    DrawHeader(dc, header_);
    if (show_banner_)
      DrawBanner(dc, banner_);
    DrawLifetime(dc, lifetime_frame_);
    DrawToday(dc, today_frame_);
    DrawTable(dc, table_frame_);
    DrawFooter(dc, footer_);
  }

  void OnSize() {
    if (!ready_ || !dialog_)
      return;
    Layout();
    InvalidateRect(dialog_, nullptr, FALSE);
  }

  void OnMinMaxInfo(MINMAXINFO* info) {
    if (!info)
      return;
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!GetMonitorInfoW(MonitorFromWindow(dialog_, MONITOR_DEFAULTTONEAREST),
                         &monitor))
      return;
    const int work_width =
        MulDiv(monitor.rcWork.right - monitor.rcWork.left, 96, dpi_) - 24;
    const int work_height =
        MulDiv(monitor.rcWork.bottom - monitor.rcWork.top, 96, dpi_) - 24;
    const int min_width = (std::max)(640, (std::min)(kMinWidth, work_width));
    const int min_height = (std::max)(480, (std::min)(kMinHeight, work_height));
    RECT wanted = {0, 0, S(min_width), S(min_height)};
    AdjustWindowRectEx(&wanted, kDialogStyle, FALSE, 0);
    info->ptMinTrackSize.x = wanted.right - wanted.left;
    info->ptMinTrackSize.y = wanted.bottom - wanted.top;
  }

  void OnDpiChanged(int dpi, const RECT* suggested) {
    dpi_ = dpi > 0 ? static_cast<UINT>(dpi) : 96;
    if (suggested) {
      SetWindowPos(dialog_, nullptr, suggested->left, suggested->top,
                   suggested->right - suggested->left,
                   suggested->bottom - suggested->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
    }
    UpdateLayoutScale();
    CreateFonts();
    RecreateBrushes();
    if (list_)
      SendMessageW(list_, LB_SETITEMHEIGHT, 0, S(42));
    Layout();
    ApplyListTheme();
    InvalidateRect(dialog_, nullptr, FALSE);
  }

  void OnSystemAppearanceChanged() {
    const bool before_dark = palette_.dark;
    const bool before_contrast = palette_.high_contrast;
    InitPalette();
    if (palette_.dark != before_dark ||
        palette_.high_contrast != before_contrast) {
      RecreateBrushes();
      ApplyWindowTheme();
      ApplyListTheme();
      Layout();
      InvalidateRect(dialog_, nullptr, FALSE);
    }
  }

  void UpdateLayoutScale() {
    if (!dialog_)
      return;
    RECT client{};
    if (!GetClientRect(dialog_, &client) || client.right <= 0 ||
        client.bottom <= 0)
      return;
    const double available_width = client.right * 96.0 / dpi_;
    const double available_height = client.bottom * 96.0 / dpi_;
    double scale = (std::min)(1.0, (std::min)(available_width / kBaseWidth,
                                             available_height / kBaseHeight));
    scale = (std::max)(0.55, scale);
    scale_ = scale;
  }

  void CenterWindow(HWND window, HWND owner) {
    if (!window)
      return;
    MONITORINFO monitor{sizeof(MONITORINFO)};
    const HMONITOR monitor_handle =
        MonitorFromWindow(owner ? owner : window, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(monitor_handle, &monitor))
      return;
    RECT desired = {0, 0, S(kBaseWidth), S(kBaseHeight)};
    AdjustWindowRectEx(&desired, kDialogStyle, FALSE, 0);
    int width = desired.right - desired.left;
    int height = desired.bottom - desired.top;
    const int work_width = monitor.rcWork.right - monitor.rcWork.left;
    const int work_height = monitor.rcWork.bottom - monitor.rcWork.top;
    width = (std::min)(width, work_width - 16);
    height = (std::min)(height, work_height - 16);
    const int x = (std::max)(
        monitor.rcWork.left,
        monitor.rcWork.left + (work_width - width) / 2);
    const int y = (std::max)(
        monitor.rcWork.top,
        monitor.rcWork.top + (work_height - height) / 2);
    SetWindowPos(window, nullptr, x, y, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
  }

  void InitPalette() {
    const bool high_contrast = SystemHighContrast();
    bool dark = SystemDarkMode();
    if (forced_theme_ == 1)
      dark = false;
    else if (forced_theme_ == 2)
      dark = true;

    palette_ = Palette{};
    palette_.high_contrast = high_contrast;
    if (high_contrast) {
      palette_.paper = GetSysColor(COLOR_WINDOW);
      palette_.panel = GetSysColor(COLOR_WINDOW);
      palette_.ink = GetSysColor(COLOR_WINDOWTEXT);
      palette_.ink2 = GetSysColor(COLOR_GRAYTEXT);
      palette_.rule = GetSysColor(COLOR_BTNSHADOW);
      palette_.chip = GetSysColor(COLOR_BTNFACE);
      palette_.signal = GetSysColor(COLOR_HIGHLIGHT);
      palette_.onSignal = GetSysColor(COLOR_HIGHLIGHTTEXT);
      palette_.trace = GetSysColor(COLOR_WINDOWTEXT);
      palette_.dark = false;
      return;
    }
    palette_.dark = dark;
    if (!dark)
      return;
    palette_.paper = RGB(0x19, 0x19, 0x19);
    palette_.panel = RGB(0x22, 0x22, 0x22);
    palette_.ink = RGB(0xed, 0xed, 0xed);
    palette_.ink2 = RGB(0xa3, 0xa3, 0xa3);
    palette_.rule = RGB(0x35, 0x35, 0x35);
    palette_.chip = RGB(0x2e, 0x2e, 0x2e);
    palette_.trace = RGB(0xff, 0xfa, 0x00);
  }

  void RecreateBrushes() {
    DestroyBrushes();
    brush_paper_ = CreateSolidBrush(palette_.paper);
    brush_panel_ = CreateSolidBrush(palette_.panel);
    brush_chip_ = CreateSolidBrush(palette_.chip);
  }

  void DestroyBrushes() {
    for (HBRUSH* brush : {&brush_paper_, &brush_panel_, &brush_chip_}) {
      if (*brush)
        DeleteObject(*brush);
      *brush = nullptr;
    }
  }

  void CreateFonts() {
    DestroyFonts();
    const auto font = [this](int size, int weight, const wchar_t* face) {
      return CreateFontW(-S(size), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    };
    font_ui_ = font(14, FW_NORMAL, kUiFontName);
    font_ui_bold_ = font(15, FW_SEMIBOLD, kUiFontName);
    font_small_ = font(12, FW_NORMAL, kUiFontName);
    font_small_bold_ = font(12, FW_SEMIBOLD, kUiFontName);
    font_tiny_ = font(10, FW_NORMAL, kUiFontName);
    font_heading_ = font(22, FW_BOLD, kUiFontName);
    font_title_ = font(30, FW_BOLD, kUiFontName);
    font_eyebrow_ = font(11, FW_SEMIBOLD, kNumFontName);
    font_num_ = font(14, FW_NORMAL, kNumFontName);
    font_num_big_ = font(28, FW_BOLD, kNumFontName);
    for (const auto& item : buttons_) {
      if (item.second)
        SendMessageW(item.second, WM_SETFONT,
                     reinterpret_cast<WPARAM>(font_ui_bold_), TRUE);
    }
    if (list_)
      SendMessageW(list_, WM_SETFONT,
                   reinterpret_cast<WPARAM>(font_ui_), TRUE);
  }

  void DestroyFonts() {
    for (HFONT* font : {&font_ui_, &font_ui_bold_, &font_small_,
                        &font_small_bold_, &font_tiny_, &font_heading_,
                        &font_title_, &font_eyebrow_, &font_num_,
                        &font_num_big_}) {
      if (*font)
        DeleteObject(*font);
      *font = nullptr;
    }
  }

  HFONT FontFor(HFONT font) const {
    if (palette_.high_contrast)
      return static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    return font ? font : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
  }

  void ApplyWindowTheme() {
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
    BOOL enabled = palette_.dark ? TRUE : FALSE;
    if (FAILED(set_attribute(dialog_, 20, &enabled, sizeof(enabled))))
      set_attribute(dialog_, 19, &enabled, sizeof(enabled));
  }

  void ApplyListTheme() {
    if (!list_)
      return;
    const wchar_t* theme = nullptr;
    if (!palette_.high_contrast)
      theme = palette_.dark ? L"DarkMode_Explorer" : L"Explorer";
    SetWindowTheme(list_, theme, nullptr);
  }

  void CreateControls() {
    list_ = CreateWindowExW(
        0, L"LISTBOX", L"逐日输入统计",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY |
            LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
        0, 0, 0, 0, dialog_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kListId)),
        GetModuleHandleW(nullptr), nullptr);
    if (list_) {
      SendMessageW(list_, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
      SendMessageW(list_, LB_SETITEMHEIGHT, 0, S(42));
      SetWindowSubclass(list_, ListSubclass, kListId,
                        reinterpret_cast<DWORD_PTR>(this));
    }

    const auto add_button = [this](int id, const wchar_t* text) {
      HWND button = CreateWindowExW(
          0, L"BUTTON", text,
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0,
          dialog_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
          GetModuleHandleW(nullptr), nullptr);
      if (!button)
        return;
      SendMessageW(button, WM_SETFONT,
                   reinterpret_cast<WPARAM>(font_ui_bold_), TRUE);
      SetWindowSubclass(button, ButtonSubclass, static_cast<UINT_PTR>(id),
                        reinterpret_cast<DWORD_PTR>(this));
      buttons_[id] = button;
    };
    add_button(kRefreshId, L"刷新");
    add_button(kCloseId, L"关闭");

    if (dialog_)
      SendMessageW(dialog_, DM_SETDEFID, kCloseId, 0);
  }

  static LRESULT CALLBACK ButtonSubclass(HWND window, UINT message,
                                         WPARAM wparam, LPARAM lparam,
                                         UINT_PTR id, DWORD_PTR ref) {
    auto* self = reinterpret_cast<StatsWindow*>(ref);
    switch (message) {
      case WM_MOUSEMOVE:
        if (!self->hot_[id]) {
          self->hot_[id] = true;
          TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, window, 0};
          TrackMouseEvent(&track);
          InvalidateRect(window, nullptr, FALSE);
        }
        break;
      case WM_MOUSELEAVE:
        if (self->hot_[id]) {
          self->hot_[id] = false;
          InvalidateRect(window, nullptr, FALSE);
        }
        break;
      case WM_SETFOCUS:
      case WM_KILLFOCUS:
        InvalidateRect(window, nullptr, FALSE);
        break;
      case WM_KEYDOWN:
        if (wparam == VK_F5 ||
            (wparam == L'R' && GetKeyState(VK_CONTROL) < 0)) {
          self->RefreshStats();
          return 0;
        }
        if (wparam == VK_ESCAPE) {
          self->RequestClose();
          return 0;
        }
        break;
      case WM_NCDESTROY:
        RemoveWindowSubclass(window, ButtonSubclass, id);
        break;
      default:
        break;
    }
    return DefSubclassProc(window, message, wparam, lparam);
  }

  static LRESULT CALLBACK ListSubclass(HWND window, UINT message,
                                       WPARAM wparam, LPARAM lparam,
                                       UINT_PTR id, DWORD_PTR ref) {
    auto* self = reinterpret_cast<StatsWindow*>(ref);
    switch (message) {
      case WM_SETFOCUS:
      case WM_KILLFOCUS:
        InvalidateRect(window, nullptr, FALSE);
        break;
      case WM_KEYDOWN:
        if (wparam == VK_F5 || (wparam == L'R' && GetKeyState(VK_CONTROL) < 0)) {
          self->RefreshStats();
          return 0;
        }
        if (wparam == VK_ESCAPE) {
          self->RequestClose();
          return 0;
        }
        break;
      case WM_NCDESTROY:
        RemoveWindowSubclass(window, ListSubclass, id);
        break;
      default:
        break;
    }
    return DefSubclassProc(window, message, wparam, lparam);
  }

  bool OnCommand(int id, int notification) {
    if (id == kRefreshId &&
        (notification == BN_CLICKED || notification == 1)) {
      RefreshStats();
      if (list_)
        SetFocus(list_);
      return true;
    }
    if ((id == kCloseId || id == IDCANCEL) &&
        (notification == BN_CLICKED || notification == 1)) {
      RequestClose();
      return true;
    }
    if (id == kListId && notification == LBN_SELCHANGE) {
      if (list_)
        InvalidateRect(list_, nullptr, FALSE);
      return true;
    }
    return false;
  }

  bool OnDrawItem(const DRAWITEMSTRUCT* item) {
    if (!item)
      return false;
    if (item->CtlType == ODT_BUTTON) {
      DrawButton(item);
      return true;
    }
    if (item->CtlType == ODT_LISTBOX) {
      DrawListRow(item);
      return true;
    }
    return false;
  }

  HBRUSH OnCtlColor(HDC dc) {
    SetTextColor(dc, palette_.ink);
    SetBkColor(dc, palette_.panel);
    SetBkMode(dc, OPAQUE);
    return brush_panel_;
  }

  void RefreshStats() {
    const std::string selected_day = SelectedDay();
    error_ = false;
    missing_ = false;
    unavailable_ = false;
    read_only_ = false;
    show_banner_ = false;
    has_lifetime_ = false;
    has_today_ = false;
    rows_.clear();
    lifetime_ = InputStatsSummary{};
    today_summary_ = InputStatsSummary{};
    today_ = CurrentLocalDay();
    status_.clear();
    detail_.clear();

    if (user_data_dir_.empty()) {
      error_ = true;
      unavailable_ = true;
      has_today_ = false;
      status_ = L"未指定用户数据目录；无法读取输入统计。";
    } else {
      std::error_code error_code;
      std::filesystem::path directory = user_data_dir_;
      if (!directory.is_absolute())
        directory = std::filesystem::absolute(directory, error_code);
      if (error_code) {
        error_ = true;
        unavailable_ = true;
        status_ = L"无法解析统计目录；无法读取输入统计。";
      } else {
        directory = directory.lexically_normal();
        user_data_dir_ = directory;
        const DWORD attributes = GetFileAttributesW(directory.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
          const DWORD code = GetLastError();
          if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) {
            missing_ = true;
            status_ =
                L"统计目录尚不存在；完成输入后，累计统计会显示在这里。";
          } else {
            error_ = true;
            unavailable_ = true;
            status_ = L"无法访问统计目录（Win32 错误 " +
                      std::to_wstring(code) + L"）。";
          }
        } else if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
          error_ = true;
          unavailable_ = true;
          status_ = L"统计路径不是目录；无法读取输入统计。";
        } else {
          if (!store_)
            store_ = std::make_unique<InputStatsStore>(user_data_dir_);
          std::string load_error;
          const bool loaded = store_->Load(&load_error);
          read_only_ = store_->read_only();
          const InputStatsSnapshot snapshot = store_->Snapshot();
          lifetime_ = snapshot.lifetime;
          rows_.reserve(snapshot.days.size());
          for (auto it = snapshot.days.rbegin(); it != snapshot.days.rend();
               ++it)
            rows_.push_back(*it);
          for (const auto& row : rows_) {
            if (row.day == today_) {
              today_summary_ = row;
              has_today_ = true;
              break;
            }
          }
          has_lifetime_ = HasMetrics(lifetime_);
          if (!loaded) {
            error_ = true;
            const std::string message =
                !load_error.empty() ? load_error : store_->last_error();
            detail_ = Widen(message);
            status_ = read_only_
                          ? L"统计文件只读（较新版本或已损坏）；本次仅显示可读部分。"
                          : L"无法读取统计文件；本次仅显示可读部分。";
          } else if (rows_.empty()) {
            status_ =
                L"还没有输入统计。完成输入后，这里会显示累计统计。";
          } else {
            status_ = L"已读取 " + std::to_wstring(rows_.size()) +
                      L" 天逐日统计（只读）。";
          }
        }
      }
    }

    if (error_ && detail_.empty())
      detail_ = status_;
    show_banner_ = error_ || read_only_;
    PopulateList(selected_day);
    if (dialog_) {
      Layout();
      InvalidateRect(dialog_, nullptr, FALSE);
    }
  }

  std::string SelectedDay() const {
    if (!list_)
      return {};
    const int selection = static_cast<int>(
        SendMessageW(list_, LB_GETCURSEL, 0, 0));
    if (selection < 0 || selection >= static_cast<int>(rows_.size()))
      return {};
    return rows_[static_cast<std::size_t>(selection)].day;
  }

  int TodayRowIndex() const {
    for (std::size_t index = 0; index < rows_.size(); ++index) {
      if (rows_[index].day == today_)
        return static_cast<int>(index);
    }
    return -1;
  }

  void PopulateList(const std::string& selected_day) {
    if (!list_)
      return;
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    int selected = -1;
    for (std::size_t index = 0; index < rows_.size(); ++index) {
      const auto& row = rows_[index];
      const std::wstring text =
          Widen(row.day) + L"\t" + FormatCount(InputStatsInputCharacters(row)) +
          L"\t" +
          FormatCount(row.peak_characters_per_minute) + L"\t" +
          FormatDecimal(InputStatsAverageCharsPerMinute(row), 1) + L"\t" +
          FormatPercent(row);
      SendMessageW(list_, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(text.c_str()));
      if (!selected_day.empty() && row.day == selected_day)
        selected = static_cast<int>(index);
    }
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    if (rows_.empty()) {
      ShowWindow(list_, SW_HIDE);
    } else {
      ShowWindow(list_, SW_SHOW);
      SendMessageW(list_, LB_SETITEMHEIGHT, 0, S(42));
      if (selected < 0)
        selected = TodayRowIndex();
      if (selected < 0)
        selected = 0;
      if (selected < static_cast<int>(rows_.size())) {
        SendMessageW(list_, LB_SETCURSEL, selected, 0);
        if (selected == 0)
          SendMessageW(list_, LB_SETTOPINDEX, 0, 0);
      }
      InvalidateRect(list_, nullptr, TRUE);
    }
    InvalidateRect(dialog_, nullptr, FALSE);
  }

  void Layout() {
    if (!dialog_)
      return;
    RECT client{};
    GetClientRect(dialog_, &client);
    const int margin = S(36);
    const int left = margin;
    const int right =
        (std::max)(left + S(240), static_cast<int>(client.right) - margin);

    header_ = {left, S(12), right, S(84)};
    const int banner_height = show_banner_ ? S(44) : 0;
    banner_ = {left, S(94), right, S(94) + banner_height};
    int top = S(104) + banner_height;
    lifetime_frame_ = {left, top, right, top + S(172)};
    today_frame_ = {left, lifetime_frame_.bottom + S(12), right,
                    lifetime_frame_.bottom + S(66)};
    const int table_top = today_frame_.bottom + S(16);
    footer_ = {left, client.bottom - S(66), right, client.bottom};
    table_frame_ = {left, table_top, right, footer_.top - S(14)};
    if (table_frame_.bottom < table_frame_.top + S(120))
      table_frame_.bottom = table_frame_.top + S(120);
    list_frame_ = {table_frame_.left, table_frame_.top + S(68),
                   table_frame_.right, table_frame_.bottom};

    const int button_height = S(36);
    const int button_width = S(98);
    const int button_y = footer_.top + S(10);
    const auto place = [this](HWND window, const RECT& rect) {
      if (!window)
        return;
      SetWindowPos(window, nullptr, rect.left, rect.top,
                   rect.right - rect.left, rect.bottom - rect.top,
                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    };
    RECT close_rect = {right - button_width, button_y, right,
                       button_y + button_height};
    RECT refresh_rect = {close_rect.left - S(12) - button_width, button_y,
                         close_rect.left - S(12), button_y + button_height};
    const auto place_button = [this, &place](int id, const RECT& rect) {
      auto it = buttons_.find(id);
      if (it != buttons_.end())
        place(it->second, rect);
    };
    place_button(kCloseId, close_rect);
    place_button(kRefreshId, refresh_rect);
    if (list_ && !rows_.empty())
      place(list_, list_frame_);
    InvalidateRect(dialog_, nullptr, FALSE);
  }

  void DrawTextIn(HDC dc, HFONT font, const std::wstring& text,
                  RECT rect, COLORREF color,
                  UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                               DT_NOPREFIX,
                  int extra = 0) {
    if (text.empty())
      return;
    HGDIOBJ old = SelectObject(dc, FontFor(font));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    SetTextCharacterExtra(dc, extra);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, flags);
    SetTextCharacterExtra(dc, 0);
    if (old)
      SelectObject(dc, old);
  }

  void DrawRule(HDC dc, int x1, int y, int x2, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, x1, y, nullptr);
    LineTo(dc, x2, y);
    SelectObject(dc, old);
    DeleteObject(pen);
  }

  void DrawRuleV(HDC dc, int x, int y1, int y2, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, x, y1, nullptr);
    LineTo(dc, x, y2);
    SelectObject(dc, old);
    DeleteObject(pen);
  }

  void FillCut(HDC dc, const RECT& rect, COLORREF fill, int cut,
               COLORREF border = CLR_NONE) {
    const int width = (std::max)(1, static_cast<int>(rect.right - rect.left));
    const int height = (std::max)(1, static_cast<int>(rect.bottom - rect.top));
    cut = (std::min)(cut, (std::min)(width, height) / 2);
    POINT points[5] = {
        {rect.left, rect.top},
        {rect.right, rect.top},
        {rect.right, rect.bottom - cut},
        {rect.right - cut, rect.bottom},
        {rect.left, rect.bottom},
    };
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

  void DrawFocus(HDC dc, const RECT& rect) {
    RECT focus = {rect.left + S(3), rect.top + S(3), rect.right - S(3),
                  rect.bottom - S(3)};
    if (palette_.high_contrast) {
      DrawFocusRect(dc, &focus);
      return;
    }
    HPEN pen = CreatePen(PS_DOT, 1, palette_.ink);
    HGDIOBJ old = SelectObject(dc, pen);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, focus.left, focus.top, focus.right, focus.bottom);
    SelectObject(dc, old_brush);
    SelectObject(dc, old);
    DeleteObject(pen);
  }

  void DrawHatch(HDC dc, const RECT& rect) {
    const COLORREF color = Blend(palette_.paper, palette_.ink,
                                 palette_.dark ? 0.20 : 0.10);
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ old = SelectObject(dc, pen);
    const int step = (std::max)(3, S(8));
    const int height = rect.bottom - rect.top;
    for (int x = rect.left - height; x < rect.right; x += step) {
      MoveToEx(dc, x, rect.bottom, nullptr);
      LineTo(dc, x + height, rect.top);
    }
    SelectObject(dc, old);
    DeleteObject(pen);
  }

  void DrawHeader(HDC dc, const RECT& rect) {
    const int strip = (std::max)(1, S(3));
    const int third = (rect.right - rect.left) / 3;
    const COLORREF colors[3] = {RGB(0xff, 0x00, 0xf0), palette_.signal,
                                RGB(0x00, 0xff, 0xa2)};
    for (int index = 0; index < 3; ++index) {
      HBRUSH brush = CreateSolidBrush(colors[index]);
      FillRect(dc,
               &RECT{rect.left + third * index, 0,
                     rect.left + third * (index + 1), strip},
               brush);
      DeleteObject(brush);
    }
    DrawTextIn(dc, font_eyebrow_, L"// INPUT STATISTICS",
               {rect.left, S(18), rect.right, S(38)}, palette_.ink2,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, S(2));
    DrawTextIn(dc, font_title_, L"输入统计",
               {rect.left, S(32), rect.right, S(78)}, palette_.ink,
               DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_num_, Widen(today_),
               {rect.right - S(260), S(24), rect.right, S(48)},
               palette_.ink2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    DrawTextIn(dc, font_tiny_,
               read_only_ ? L"READ-ONLY // 只读显示" : L"LOCAL ONLY // 仅本地",
               {rect.right - S(280), S(48), rect.right, S(66)},
               palette_.ink2,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawRule(dc, rect.left, S(84), rect.right, palette_.rule);
  }

  void DrawBanner(HDC dc, const RECT& rect) {
    HBRUSH chip = CreateSolidBrush(palette_.chip);
    FillRect(dc, &rect, chip);
    DeleteObject(chip);
    HBRUSH accent = CreateSolidBrush(palette_.signal);
    FillRect(dc, &RECT{rect.left, rect.top, rect.left + S(4), rect.bottom},
             accent);
    DeleteObject(accent);
    const wchar_t* label = read_only_ ? L"READ-ONLY // 只读" : L"ERROR // 读取失败";
    DrawTextIn(dc, font_tiny_, label,
               {rect.left + S(12), rect.top + S(4), rect.left + S(166),
                rect.bottom - S(4)},
               palette_.ink2,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, S(1));
    const std::wstring& message = detail_.empty() ? status_ : detail_;
    DrawTextIn(dc, font_small_, message,
               {rect.left + S(174), rect.top + S(4), rect.right - S(10),
                rect.bottom - S(4)},
               palette_.ink,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS |
                   DT_NOPREFIX);
  }

  void DrawSection(HDC dc, int x, int y, const wchar_t* english,
                   const wchar_t* chinese) {
    DrawTextIn(dc, font_eyebrow_, std::wstring(L"// ") + english,
               {x, y, x + S(520), y + S(18)}, palette_.ink2,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, S(2));
    DrawTextIn(dc, font_ui_bold_, chinese,
               {x, y + S(14), x + S(520), y + S(40)}, palette_.ink,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  }

  void DrawLifetime(HDC dc, const RECT& rect) {
    DrawSection(dc, rect.left, rect.top, L"LIFETIME", L"累计");
    const int top = rect.top + S(46);
    const int height = S(88);
    const int column_width = (rect.right - rect.left) / 4;
    const std::wstring values[4] = {
        has_lifetime_ ? FormatCount(InputStatsInputCharacters(lifetime_)) : L"—",
        has_lifetime_ ? FormatCount(lifetime_.peak_characters_per_minute)
                      : L"—",
        has_lifetime_ ? FormatDecimal(
                            InputStatsAverageCharsPerMinute(lifetime_), 1)
                      : L"—",
        has_lifetime_ ? FormatPercent(lifetime_) : L"—",
    };
    const wchar_t* labels[4] = {L"累计输入字数", L"峰值速度 字/分",
                                L"平均速度 字/分", L"删除占比"};
    const wchar_t* notes[4] = {L"候选 + 直出", L"60 秒滚动窗口",
                               L"仅按活跃时长", L"退格 / 删除按键"};
    for (int index = 0; index < 4; ++index) {
      const int left = rect.left + column_width * index;
      const int right = index == 3 ? rect.right : left + column_width;
      if (index > 0)
        DrawRuleV(dc, left, top, top + height, palette_.rule);
      DrawTextIn(dc, font_num_big_, values[index],
                 {left + S(6), top, right - S(12), top + S(46)},
                 palette_.ink,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
      DrawTextIn(dc, font_small_, labels[index],
                 {left + S(6), top + S(46), right - S(12), top + S(66)},
                 palette_.ink2,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                     DT_END_ELLIPSIS);
      DrawTextIn(dc, font_tiny_, notes[index],
                 {left + S(6), top + S(66), right - S(12), top + S(84)},
                 palette_.ink2,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                     DT_END_ELLIPSIS);
    }
    std::wstring detail;
    if (has_lifetime_) {
      detail = L"候选确认 " +
               FormatDecimal(InputStatsCandidateRatio(lifetime_) * 100.0, 1) +
               L"% · 直出 " + FormatCount(lifetime_.direct_characters) +
               L" 字 · 每字按键 " +
               FormatDecimal(InputStatsKeysPerCharacter(lifetime_), 2) + L" 次";
    } else {
      detail = L"候选确认占比、直出字数与每字按键数会显示在这里。";
    }
    DrawTextIn(dc, font_tiny_, detail,
               {rect.left + S(6), rect.top + S(134), rect.right - S(6),
                rect.top + S(158)},
               palette_.ink2,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                   DT_END_ELLIPSIS);
    DrawRule(dc, rect.left, rect.bottom - S(12), rect.right, palette_.rule);
  }

  void DrawToday(HDC dc, const RECT& rect) {
    HBRUSH chip = CreateSolidBrush(palette_.chip);
    FillRect(dc, &rect, chip);
    DeleteObject(chip);
    RECT tag = {rect.left, rect.top, rect.left + S(66), rect.bottom};
    FillCut(dc, tag, palette_.signal, S(7));
    DrawTextIn(dc, font_small_bold_, L"今日",
               {tag.left + S(6), tag.top, tag.right - S(6), tag.bottom},
               palette_.onSignal,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_num_, Widen(today_),
               {tag.right + S(14), rect.top + S(10), tag.right + S(150),
                rect.bottom - S(8)},
               palette_.ink,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    const int fields_left = tag.right + S(158);
    const int fields_right = rect.right - S(8);
    const int field_width = (std::max)(S(80), (fields_right - fields_left) / 4);
    const std::wstring values[4] = {
        has_today_ ? FormatCount(InputStatsInputCharacters(today_summary_))
                   : L"0",
        has_today_ ? FormatCount(today_summary_.peak_characters_per_minute)
                   : L"—",
        has_today_
            ? FormatDecimal(InputStatsAverageCharsPerMinute(today_summary_), 1)
            : L"—",
        has_today_ ? FormatPercent(today_summary_) : L"—",
    };
    const wchar_t* labels[4] = {L"输入字数", L"峰值 字/分", L"均速 字/分",
                                L"删除占比"};
    for (int index = 0; index < 4; ++index) {
      const int left = fields_left + field_width * index;
      const int right =
          index == 3 ? fields_right : (std::min)(fields_right, left + field_width);
      if (index > 0)
        DrawRuleV(dc, left, rect.top + S(8), rect.bottom - S(8),
                  palette_.rule);
      DrawTextIn(dc, font_tiny_, labels[index],
                 {left + S(10), rect.top + S(6), right - S(6),
                  rect.top + S(22)},
                 palette_.ink2,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                     DT_END_ELLIPSIS);
      DrawTextIn(dc, font_ui_bold_, values[index],
                 {left + S(10), rect.top + S(22), right - S(6),
                  rect.bottom - S(6)},
                 palette_.ink,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
  }

  void DrawTable(HDC dc, const RECT& rect) {
    DrawSection(dc, rect.left, rect.top, L"DAILY", L"逐日统计");
    const std::wstring count = std::to_wstring(rows_.size()) + L" 天";
    DrawTextIn(dc, font_num_, count,
               {rect.right - S(260), rect.top + S(8), rect.right - S(136),
                rect.top + S(32)},
               palette_.ink2,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_tiny_, L"NEWEST FIRST",
               {rect.right - S(132), rect.top + S(8), rect.right,
                rect.top + S(32)},
               palette_.ink2,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    if (rows_.empty()) {
      RECT empty = {rect.left, rect.top + S(42), rect.right, rect.bottom};
      DrawEmptyState(dc, empty);
      return;
    }

    const RECT header = {rect.left, rect.top + S(38), rect.right,
                         rect.top + S(67)};
    DrawRule(dc, header.left, header.top, header.right, palette_.rule);
    DrawRule(dc, header.left, header.bottom, header.right, palette_.rule);
    const TableColumns columns = ComputeColumns(header);
    DrawTextIn(dc, font_tiny_, L"#",
               {columns.no - S(28), header.top, columns.no, header.bottom},
               palette_.ink2,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_small_, L"日期",
               {columns.no + S(8), header.top, columns.date - S(8),
                header.bottom},
               palette_.ink2,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_small_, L"输入字数",
               {columns.date, header.top, columns.chars - S(10),
                header.bottom},
               palette_.ink2,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_small_, L"峰值 / 分",
               {columns.chars, header.top, columns.peak - S(10),
                header.bottom},
               palette_.ink2,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_small_, L"均速 / 分",
               {columns.peak, header.top, columns.average - S(10),
                header.bottom},
               palette_.ink2,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_small_, L"删除占比",
               {columns.average, header.top, columns.right - S(10),
                header.bottom},
               palette_.ink2,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  }

  void DrawEmptyState(HDC dc, const RECT& rect) {
    if (rect.bottom <= rect.top)
      return;
    const int hatch_height =
        (std::min)(S(48), static_cast<int>(rect.bottom - rect.top));
    DrawHatch(dc, {rect.left, rect.top, rect.right, rect.top + hatch_height});
    DrawRule(dc, rect.left, rect.top, rect.right, palette_.rule);
    HBRUSH accent = CreateSolidBrush(palette_.signal);
    FillRect(dc,
             &RECT{rect.left + S(18), rect.top + S(58),
                   rect.left + S(22), rect.top + S(78)},
             accent);
    DeleteObject(accent);
    const wchar_t* title =
        unavailable_ || missing_ ? L"统计尚不可用" : L"尚无逐日统计";
    DrawTextIn(dc, font_heading_, title,
               {rect.left + S(34), rect.top + S(50), rect.right - S(24),
                rect.top + S(92)},
               palette_.ink,
               DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX |
                   DT_END_ELLIPSIS);
    std::wstring message = status_;
    if (!unavailable_ && !missing_ && !error_)
      message = L"候选确认或直接上屏后，按日期累计的字数、峰值速度与删除占比会显示在这里。";
    DrawTextIn(dc, font_small_, message,
               {rect.left + S(34), rect.top + S(96), rect.right - S(24),
                rect.bottom - S(16)},
               palette_.ink2,
               DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
  }

  void DrawFooter(HDC dc, const RECT& rect) {
    DrawRule(dc, rect.left, rect.top, rect.right, palette_.rule);
    const bool attention = error_ || read_only_ || missing_;
    int status_left = rect.left;
    if (attention) {
      HBRUSH flag = CreateSolidBrush(palette_.signal);
      FillRect(dc,
               &RECT{rect.left, rect.top + S(14), rect.left + S(8),
                     rect.top + S(22)},
               flag);
      DeleteObject(flag);
      status_left += S(16);
    }
    DrawTextIn(dc, font_small_, status_,
               {status_left, rect.top + S(8), rect.right - S(226),
                rect.top + S(30)},
               palette_.ink,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS |
                   DT_NOPREFIX);
    DrawTextIn(dc, font_tiny_,
               L"只读读取计数与时长；不保存任何输入文字。",
               {rect.left, rect.top + S(32), rect.right - S(226),
                rect.top + S(48)},
               palette_.ink2,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(dc, font_tiny_, std::wstring(L"FILE ") + kInputStatsFileName,
               {rect.left, rect.top + S(48), rect.right - S(226),
                rect.bottom},
               palette_.ink2,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                   DT_END_ELLIPSIS);
  }

  void DrawButton(const DRAWITEMSTRUCT* item) {
    HDC dc = item->hDC;
    const RECT rect = item->rcItem;
    const int id = static_cast<int>(item->CtlID);
    const bool hot = hot_[static_cast<UINT_PTR>(id)];
    const bool focused = (item->itemState & ODS_FOCUS) != 0;
    const bool pressed = (item->itemState & ODS_SELECTED) != 0;

    const bool primary = id == kCloseId;
    const bool accent = hot || pressed;
    const COLORREF fill =
        accent ? palette_.signal : (primary ? palette_.ink : palette_.panel);
    const COLORREF text = accent ? palette_.onSignal
                                 : (primary ? palette_.paper : palette_.ink);
    FillCut(dc, rect, fill, S(primary ? 7 : 6),
            accent ? CLR_NONE : palette_.rule);
    DrawTextIn(dc, font_ui_bold_, WindowText(item->hwndItem),
               {rect.left + S(10), rect.top, rect.right - S(10), rect.bottom},
               text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (focused)
      DrawFocus(dc, rect);
  }

  void DrawListRow(const DRAWITEMSTRUCT* item) {
    if (item->itemID == static_cast<UINT>(-1))
      return;
    const int index = static_cast<int>(item->itemID);
    if (index < 0 || index >= static_cast<int>(rows_.size()))
      return;
    const auto& row = rows_[static_cast<std::size_t>(index)];
    const RECT rect = item->rcItem;
    const bool selected = (item->itemState & ODS_SELECTED) != 0;
    const bool focused = (item->itemState & ODS_FOCUS) != 0;
    const bool today = row.day == today_;

    FillRect(item->hDC, &rect, selected ? brush_chip_ : brush_panel_);
    if (today) {
      HBRUSH accent = CreateSolidBrush(palette_.signal);
      FillRect(item->hDC,
               &RECT{rect.left, rect.top, rect.left + S(3), rect.bottom},
               accent);
      DeleteObject(accent);
    } else if (selected) {
      HBRUSH trace = CreateSolidBrush(palette_.trace);
      FillRect(item->hDC,
               &RECT{rect.left, rect.top, rect.left + S(3), rect.bottom},
               trace);
      DeleteObject(trace);
    }
    DrawRule(item->hDC, rect.left + S(8), rect.bottom - 1, rect.right - S(8),
             palette_.rule);

    const TableColumns columns = ComputeColumns(rect);
    wchar_t number[16] = {};
    swprintf_s(number, L"%02d", index + 1);
    DrawTextIn(item->hDC, font_num_, number,
               {columns.no - S(28), rect.top, columns.no, rect.bottom},
               palette_.ink2,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(item->hDC, today ? font_ui_bold_ : font_ui_, Widen(row.day),
               {columns.no + S(10), rect.top, columns.date - S(8),
                rect.bottom},
               palette_.ink,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(item->hDC, font_num_,
               FormatCount(InputStatsInputCharacters(row)),
               {columns.date, rect.top, columns.chars - S(10), rect.bottom},
               palette_.ink,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(item->hDC, font_num_,
               FormatCount(row.peak_characters_per_minute),
               {columns.chars, rect.top, columns.peak - S(10), rect.bottom},
               palette_.ink,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(item->hDC, font_num_,
               FormatDecimal(InputStatsAverageCharsPerMinute(row), 1),
               {columns.peak, rect.top, columns.average - S(10), rect.bottom},
               palette_.ink,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextIn(item->hDC, font_num_, FormatPercent(row),
               {columns.average, rect.top, columns.right - S(10), rect.bottom},
               palette_.ink,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (focused)
      DrawFocus(item->hDC, rect);
  }

  HWND dialog_ = nullptr;
  HWND owner_ = nullptr;
  std::vector<BYTE> template_;
  std::filesystem::path user_data_dir_;
  std::unique_ptr<InputStatsStore> store_;
  InputStatsSummary lifetime_;
  InputStatsSummary today_summary_;
  std::vector<InputStatsSummary> rows_;
  std::string today_;
  std::wstring status_;
  std::wstring detail_;
  bool error_ = false;
  bool missing_ = false;
  bool unavailable_ = false;
  bool read_only_ = false;
  bool show_banner_ = false;
  bool has_lifetime_ = false;
  bool has_today_ = false;
  bool ready_ = false;
  int forced_theme_ = 0;
  int result_ = 0;

  UINT dpi_ = 96;
  double scale_ = 1.0;
  Palette palette_;
  HFONT font_ui_ = nullptr;
  HFONT font_ui_bold_ = nullptr;
  HFONT font_small_ = nullptr;
  HFONT font_small_bold_ = nullptr;
  HFONT font_tiny_ = nullptr;
  HFONT font_heading_ = nullptr;
  HFONT font_title_ = nullptr;
  HFONT font_eyebrow_ = nullptr;
  HFONT font_num_ = nullptr;
  HFONT font_num_big_ = nullptr;
  HBRUSH brush_paper_ = nullptr;
  HBRUSH brush_panel_ = nullptr;
  HBRUSH brush_chip_ = nullptr;
  HWND list_ = nullptr;
  std::map<int, HWND> buttons_;
  std::map<UINT_PTR, bool> hot_;
  RECT header_{};
  RECT banner_{};
  RECT lifetime_frame_{};
  RECT today_frame_{};
  RECT table_frame_{};
  RECT list_frame_{};
  RECT footer_{};
};

inline int ShowInputStatsWindowImpl(const std::filesystem::path& user_data_dir) {
  StatsWindow window(GetActiveWindow(), user_data_dir);
  return window.DoModal();
}

}  // namespace input_stats_window

inline int ShowInputStatsWindow(const std::filesystem::path& user_data_dir) {
  return input_stats_window::ShowInputStatsWindowImpl(user_data_dir);
}

}  // namespace weasel::deployer

#endif  // ENDFIELD_INPUT_STATS_WINDOW_H
