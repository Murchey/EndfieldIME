// Isolated native candidate preview for visual verification.
// Uses the product WeaselUI static library, no service, no install, no config.
#include <windows.h>

#include <EndfieldAppearance.h>
#include <WeaselUI.h>
#include "d2d.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <shellapi.h>
#include <atlimage.h>
#include <filesystem>
#include <vector>

using namespace weasel;

namespace {


struct Options {
  bool dark = false;
  int motion = 2;
  int hold_ms = 6000;
  bool horizontal = false;
  int font_point = 14;
  std::wstring info_path = L"preview-info.txt";
  std::wstring capture_dir;
  int cancel_at = -1;
};

Options Parse(int argc, wchar_t** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    const std::wstring a = argv[i];
    if (a == L"--dark") o.dark = true;
    else if (a == L"--light") o.dark = false;
    else if (a == L"--horizontal") o.horizontal = true;
    else if (a.rfind(L"--motion=", 0) == 0) o.motion = _wtoi(a.c_str() + 9);
    else if (a.rfind(L"--hold=", 0) == 0) o.hold_ms = _wtoi(a.c_str() + 7);
    else if (a.rfind(L"--font=", 0) == 0) o.font_point = _wtoi(a.c_str() + 7);
    else if (a.rfind(L"--info=", 0) == 0) o.info_path = a.substr(7);
    else if (a.rfind(L"--capture=", 0) == 0) o.capture_dir = a.substr(10);
    else if (a.rfind(L"--cancel-at=", 0) == 0) o.cancel_at = _wtoi(a.c_str() + 12);
  }
  return o;
}

UI* capture_ui = nullptr;
Options capture_options;
ULONGLONG capture_start = 0;
size_t capture_index = 0;
bool capture_cancelled = false;
const int capture_times[] = {0, 40, 80, 120, 160, 200, 260, 360};

void CaptureFrame(HWND panel, int milliseconds) {
  RECT rect{};
  GetClientRect(panel, &rect);
  CImage image;
  image.Create(rect.right, rect.bottom, 32);
  HDC dc = image.GetDC();
  SendMessageW(panel, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
  image.ReleaseDC();
  wchar_t name[64];
  swprintf_s(name, L"frame-%03d.png", milliseconds);
  image.Save((std::filesystem::path(capture_options.capture_dir) / name).c_str(),
             Gdiplus::ImageFormatPNG);
}

LRESULT CALLBACK HostProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_TIMER && w == 2 && capture_ui) {
    KillTimer(h, 2);
    capture_ui->Hide();
    capture_ui->Show();
    capture_start = GetTickCount64();
    CaptureFrame(capture_ui->hwnd(), 0);
    capture_index = 1;
    SetTimer(h, 3, 10, nullptr);
    return 0;
  }
  if (m == WM_TIMER && w == 3 && capture_ui) {
    const int elapsed = int(GetTickCount64() - capture_start);
    if (!capture_cancelled && capture_options.cancel_at >= 0 &&
        elapsed >= capture_options.cancel_at) {
      capture_ui->ctx().cinfo.highlighted = 1;
      capture_ui->Refresh();
      capture_cancelled = true;
    }
    if (capture_index < _countof(capture_times) &&
        elapsed >= capture_times[capture_index]) {
      CaptureFrame(capture_ui->hwnd(), capture_times[capture_index]);
      ++capture_index;
    }
    if (capture_index == _countof(capture_times)) {
      KillTimer(h, 3);
      PostQuitMessage(0);
    }
    return 0;
  }
  if (m == WM_TIMER) { PostQuitMessage(0); return 0; }
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcW(h, m, w, l);
}

void FillStyle(UIStyle& s, const Options& o) {
  s.font_face = L"Microsoft YaHei";
  s.label_font_face = L"Microsoft YaHei";
  s.comment_font_face = L"Microsoft YaHei";
  s.font_point = o.font_point;
  s.label_font_point = o.font_point;
  s.comment_font_point = o.font_point;
  s.candidate_abbreviate_length = 0;
  s.layout_type = o.horizontal ? UIStyle::LAYOUT_HORIZONTAL
                               : UIStyle::LAYOUT_VERTICAL;
  s.align_type = UIStyle::ALIGN_CENTER;
  s.min_width = 160;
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
  s.inline_preedit = false;
  s.hover_type = UIStyle::NONE;
  s.preedit_type = UIStyle::COMPOSITION;
  s.client_caps = INLINE_PREEDIT_CAPABLE;
  EndfieldAppearance p;
  p.theme = 1;
  p.color_mode = o.dark ? 2 : 1;
  p.font_point = o.font_point;
  p.layout = o.horizontal ? UIStyle::LAYOUT_HORIZONTAL
                          : UIStyle::LAYOUT_VERTICAL;
  p.contours = true;
  ApplyEndfieldAppearance(s, p, o.dark);
  s.endfield_motion = o.motion;
}

void FillContext(Context& c) {
  c.preedit = Text(L"zhong");
  c.preedit.attributes.emplace_back(0, 5, HIGHLIGHTED);
  c.cinfo.currentPage = 0;
  c.cinfo.totalPages = 1;
  c.cinfo.highlighted = 0;
  c.cinfo.is_last_page = true;
  c.cinfo.labels = {Text(L"1"), Text(L"2"), Text(L"3"), Text(L"4")};
  c.cinfo.candies = {Text(L"终末地"), Text(L"终末"), Text(L"终端"),
                     Text(L"终结")};
  c.cinfo.comments = {Text(L"zhōng mò dì"), Text(L"zhōng mò"),
                      Text(L"zhōng duān"), Text(L"zhōng jié")};
}

Status MakeStatus() {
  Status s;
  s.composing = true;
  s.schema_name = L"终末地";
  s.schema_id = L"endfield_preview";
  return s;
}
}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const HRESULT devices = DeviceResources::Get().EnsureInitialized();
  if (FAILED(com) || FAILED(devices)) return 4;
  SetWeaselLogLevel(1);
  const Options o = Parse(argc, argv);
  if (argv) LocalFree(argv);
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  WNDCLASSW wc = {};
  wc.lpfnWndProc = HostProc;
  wc.hInstance = inst;
  wc.lpszClassName = L"EFVerificationHost";
  RegisterClassW(&wc);
  HWND host = CreateWindowExW(0, wc.lpszClassName, L"EF verification host", 0,
                              0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
  if (!host) return 2;

  UI ui;
  if (!ui.Create(nullptr, false)) return 3;
  FillStyle(ui.style(), o);
  Context ctx;
  FillContext(ctx);
  ui.Update(ctx, MakeStatus());
  RECT anchor{760, 620, 980, 650};
  ui.UpdateInputPosition(anchor);
  ui.Refresh();
  ui.Show();

  HWND panel = ui.hwnd();
  RECT r{};
  if (panel) GetWindowRect(panel, &r);
  wchar_t module[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, module, MAX_PATH);
  std::wstring info_path = o.info_path;
  if (info_path.find(L":") == std::wstring::npos) {
    std::wstring dir = module;
    dir.erase(dir.find_last_of(L"\\") + 1);
    info_path = dir + info_path;
  }
  FILE* fp = nullptr;
  const errno_t open_result = _wfopen_s(&fp, info_path.c_str(), L"w, ccs=UTF-8");
  if (open_result == 0 && fp) {
    fwprintf(fp, L"{\n  \"hwnd\": %llu,\n  \"left\": %ld,\n  \"top\": %ld,\n"
                 L"  \"right\": %ld,\n  \"bottom\": %ld,\n"
                 L"  \"width\": %ld,\n  \"height\": %ld,\n"
                 L"  \"dark\": %s,\n  \"motion\": %d,\n"
                 L"  \"font_point\": %d,\n  \"horizontal\": %s\n}\n",
             (unsigned long long)(ULONG_PTR)panel, r.left, r.top, r.right,
             r.bottom, r.right - r.left, r.bottom - r.top,
             o.dark ? L"true" : L"false", o.motion, o.font_point,
             o.horizontal ? L"true" : L"false");
    fclose(fp);
  }
  wprintf(L"hwnd=%llu rect=%ld,%ld,%ld,%ld show=%d\n",
          (unsigned long long)(ULONG_PTR)panel, r.left, r.top, r.right,
          r.bottom, panel ? IsWindowVisible(panel) : 0);

  if (!o.capture_dir.empty()) {
    std::filesystem::create_directories(o.capture_dir);
    capture_ui = &ui;
    capture_options = o;
    SetTimer(host, 2, 700, nullptr);
  }
  SetTimer(host, 1, (UINT)(o.hold_ms > 0 ? o.hold_ms : 6000), nullptr);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  ui.Destroy(true);
  DestroyWindow(host);
  return 0;
}