#pragma once

#include <windows.h>

#include <EndfieldAppearance.h>
#include <WeaselUI.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Resource-free, modal appearance editor. The owner persists the returned
// preferences after DoModal() returns IDOK. The two base styles are supplied
// by the caller using UIStyleSettings::LoadPreviewStyle.
class EndfieldAppearanceDialog {
 public:
  EndfieldAppearanceDialog(weasel::UIStyle light,
                           weasel::UIStyle dark,
                           const weasel::EndfieldAppearance& initial)
      : light_style_(std::move(light)),
        dark_style_(std::move(dark)),
        committed_(initial),
        draft_(initial) {}

  INT_PTR DoModal(HWND owner) {
    draft_ = committed_;
    BuildTemplate();
    const auto result = DialogBoxIndirectParamW(
        GetModuleHandleW(nullptr),
        reinterpret_cast<const DLGTEMPLATE*>(template_.data()), owner,
        DialogProc, reinterpret_cast<LPARAM>(this));
    preview_.reset();
    dialog_ = nullptr;
    return result;
  }

  const weasel::EndfieldAppearance& appearance() const { return committed_; }

 private:
  enum ControlId {
    kPreviewHost = 100,
    kTheme = 101,
    kColorMode = 102,
    kLayout = 103,
    kFontPoint = 104,
    kInheritFont = 105,
    kContours = 106,
    kLargeFont = 107,
    kHint = 108,
    kReset = 114,
    kOk = IDOK,
    kCancel = IDCANCEL,
  };

  static constexpr UINT kRefreshPreview = WM_APP + 1;
  static constexpr DWORD kDialogStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU |
                                        DS_MODALFRAME | DS_SETFONT | DS_CENTER;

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

  static void AppendControl(std::vector<BYTE>& bytes,
                            DWORD style,
                            short x,
                            short y,
                            short width,
                            short height,
                            WORD id,
                            WORD classAtom,
                            const wchar_t* title) {
    AlignDword(bytes);
    DLGITEMTEMPLATE item{};
    item.style = style;
    item.dwExtendedStyle = 0;
    item.x = x;
    item.y = y;
    item.cx = width;
    item.cy = height;
    item.id = id;
    const size_t offset = bytes.size();
    bytes.resize(offset + sizeof(item));
    std::memcpy(bytes.data() + offset, &item, sizeof(item));
    AppendWord(bytes, 0xFFFF);
    AppendWord(bytes, classAtom);
    AppendWide(bytes, title);
    AppendWord(bytes, 0);
  }

  void BuildTemplate() {
    constexpr DWORD child = WS_CHILD | WS_VISIBLE;
    constexpr DWORD label = child | SS_LEFT;
    constexpr DWORD combo = child | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST;
    constexpr DWORD check = child | WS_TABSTOP | BS_AUTOCHECKBOX;
    constexpr DWORD button = child | WS_TABSTOP;
    constexpr WORD button_class = 0x0080;
    constexpr WORD edit_class = 0x0081;
    constexpr WORD static_class = 0x0082;
    constexpr WORD combo_class = 0x0085;
    struct Control {
      DWORD style;
      short x, y, w, h;
      WORD id, atom;
      const wchar_t* text;
    };
    // Static labels directly precede their native inputs in the tab order.
    constexpr Control controls[] = {
        {label, 12, 9, 294, 12, 109, static_class,
         L"// CANDIDATE PREVIEW  候选窗预览"},
        {child | SS_ETCHEDFRAME, 12, 24, 294, 81, kPreviewHost, static_class,
         L""},
        {label, 12, 113, 135, 12, 110, static_class, L"主题(&T)"},
        {combo, 12, 127, 140, 96, kTheme, combo_class, L""},
        {label, 164, 113, 142, 12, 111, static_class, L"深浅模式(&C)"},
        {combo, 164, 127, 142, 96, kColorMode, combo_class, L""},
        {label, 12, 149, 140, 12, 112, static_class, L"候选布局(&L)"},
        {combo, 12, 163, 140, 96, kLayout, combo_class, L""},
        {label, 164, 149, 142, 12, 113, static_class,
         L"候选字号（8–72 pt）(&F)"},
        {child | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL, 164, 163,
         40, 15, kFontPoint, edit_class, L""},
        {check, 212, 163, 94, 15, kInheritFont, button_class,
         L"继承方案字号(&I)"},
        {check, 12, 187, 145, 16, kContours, button_class,
         L"大字时自动显示等高线(&G)"},
        {button, 164, 185, 81, 18, kLargeFont, button_class,
         L"大字：24 pt(&B)"},
        {label, 12, 211, 294, 17, kHint, static_class,
         L"应用后生效；取消不保存。"},
        {button, 12, 232, 74, 18, kReset, button_class, L"恢复默认"},
        {button | BS_DEFPUSHBUTTON, 194, 232, 54, 18, kOk, button_class,
         L"应用"},
        {button | BS_PUSHBUTTON, 252, 232, 54, 18, kCancel, button_class,
         L"取消"},
    };

    DLGTEMPLATE dialog{};
    dialog.style = kDialogStyle | WS_VISIBLE;
    dialog.cdit = static_cast<WORD>(sizeof(controls) / sizeof(controls[0]));
    dialog.cx = 318;
    dialog.cy = 260;
    template_.resize(sizeof(dialog));
    std::memcpy(template_.data(), &dialog, sizeof(dialog));
    AppendWord(template_, 0);  // No menu.
    AppendWord(template_, 0);  // Default dialog class.
    AppendWide(template_, L"EndfieldIME | 候选窗外观");
    AppendWord(template_, 9);
    AppendWide(template_, L"Segoe UI");
    for (const auto& c : controls)
      AppendControl(template_, c.style, c.x, c.y, c.w, c.h, c.id, c.atom,
                    c.text);
  }

  static INT_PTR CALLBACK DialogProc(HWND dialog,
                                     UINT message,
                                     WPARAM wParam,
                                     LPARAM lParam) {
    EndfieldAppearanceDialog* self =
        reinterpret_cast<EndfieldAppearanceDialog*>(
            GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
      self = reinterpret_cast<EndfieldAppearanceDialog*>(lParam);
      SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(self));
      self->dialog_ = dialog;
      self->Initialize();
      return TRUE;
    }
    if (!self)
      return FALSE;
    if (message == WM_COMMAND)
      return self->OnCommand(LOWORD(wParam), HIWORD(wParam));
    if (message == WM_SETTINGCHANGE || message == WM_THEMECHANGED ||
        message == WM_DPICHANGED) {
      PostMessageW(dialog, kRefreshPreview, 0, 0);
    }
    if (message == kRefreshPreview) {
      self->UpdatePreview();
      return TRUE;
    }
    if (message == WM_WINDOWPOSCHANGED)
      self->PositionPreview();
    if (message == WM_DESTROY) {
      self->preview_.reset();
      self->preview_host_ = nullptr;
    }
    if (message == WM_CLOSE) {
      EndDialog(dialog, IDCANCEL);
      return TRUE;
    }
    return FALSE;
  }

  void Initialize() {
    HWND theme = GetDlgItem(dialog_, kTheme);
    AddChoice(theme, L"经典 Weasel", 0);
    AddChoice(theme, L"终末地风格", 1);
    SelectData(theme, draft_.theme);

    HWND colorMode = GetDlgItem(dialog_, kColorMode);
    AddChoice(colorMode, L"跟随 Windows", 0);
    AddChoice(colorMode, L"浅色", 1);
    AddChoice(colorMode, L"深色", 2);
    SelectData(colorMode, draft_.color_mode);

    HWND layout = GetDlgItem(dialog_, kLayout);
    AddChoice(layout, L"继承方案", -1);
    AddChoice(layout, L"纵向候选", weasel::UIStyle::LAYOUT_VERTICAL);
    AddChoice(layout, L"横向候选", weasel::UIStyle::LAYOUT_HORIZONTAL);
    AddChoice(layout, L"竖排文字", weasel::UIStyle::LAYOUT_VERTICAL_TEXT);
    AddChoice(layout, L"全屏纵向", weasel::UIStyle::LAYOUT_VERTICAL_FULLSCREEN);
    AddChoice(layout, L"全屏横向",
              weasel::UIStyle::LAYOUT_HORIZONTAL_FULLSCREEN);
    AddChoice(layout, L"全屏竖排",
              weasel::UIStyle::LAYOUT_VERTICAL_TEXT_FULLSCREEN);
    SelectData(layout, draft_.layout);

    CheckDlgButton(dialog_, kInheritFont,
                   draft_.font_point == 0 ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog_, kContours,
                   draft_.contours ? BST_CHECKED : BST_UNCHECKED);
    SendDlgItemMessageW(dialog_, kFontPoint, EM_SETLIMITTEXT, 2, 0);
    SetDlgItemInt(
        dialog_, kFontPoint,
        draft_.font_point == 0 ? EffectiveFontPoint() : draft_.font_point,
        FALSE);
    EnableWindow(GetDlgItem(dialog_, kFontPoint), draft_.font_point != 0);

    preview_host_ = GetDlgItem(dialog_, kPreviewHost);
    preview_ = std::make_unique<weasel::UI>();
    if (preview_->Create(dialog_, true)) {
      // The decorative sample should not take focus or be draggable.
      EnableWindow(preview_->hwnd(), FALSE);
    } else {
      preview_.reset();
      SetDlgItemTextW(dialog_, kHint,
                      L"候选窗预览不可用。仍可修改和应用设置。");
      PostMessageW(dialog_, kRefreshPreview, 0, 0);
      return;
    }
    preview_->ctx() = PreviewContext();
    preview_->status() = PreviewStatus();
    PostMessageW(dialog_, kRefreshPreview, 0, 0);
  }

  weasel::Context PreviewContext() const {
    weasel::Context context;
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
    context.cinfo.comments = {
        weasel::Text(L"Endfield"), weasel::Text(L"hòu xuǎn"),
        weasel::Text(L"jiè miàn"), weasel::Text(L"shè jì")};
    return context;
  }

  weasel::Status PreviewStatus() const {
    weasel::Status status;
    status.composing = true;
    status.schema_name = L"输入预览";
    status.schema_id = L"endfield_appearance_preview";
    return status;
  }

  int EffectiveFontPoint() const {
    const bool dark =
        draft_.color_mode == 2 || (draft_.color_mode == 0 && IsUserDarkMode());
    const int fromStyle =
        dark ? dark_style_.font_point : light_style_.font_point;
    return std::clamp(fromStyle > 0 ? fromStyle : 14, 8, 72);
  }

  static void AddChoice(HWND combo, const wchar_t* text, LPARAM data) {
    const LRESULT index =
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
    if (index != CB_ERR && index != CB_ERRSPACE)
      SendMessageW(combo, CB_SETITEMDATA, static_cast<WPARAM>(index), data);
  }

  static void SelectData(HWND combo, int data) {
    const LRESULT count = SendMessageW(combo, CB_GETCOUNT, 0, 0);
    for (LRESULT i = 0; i < count; ++i) {
      if (static_cast<int>(SendMessageW(combo, CB_GETITEMDATA,
                                        static_cast<WPARAM>(i), 0)) == data) {
        SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(i), 0);
        return;
      }
    }
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
  }

  int SelectedData(int control) const {
    const HWND combo = GetDlgItem(dialog_, control);
    const LRESULT index = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (index == CB_ERR)
      return 0;
    return static_cast<int>(
        SendMessageW(combo, CB_GETITEMDATA, static_cast<WPARAM>(index), 0));
  }

  void ReadDraft() {
    draft_.theme = SelectedData(kTheme);
    draft_.color_mode = SelectedData(kColorMode);
    draft_.layout = SelectedData(kLayout);
    draft_.contours = IsDlgButtonChecked(dialog_, kContours) == BST_CHECKED;
    draft_.font_point = IsDlgButtonChecked(dialog_, kInheritFont) == BST_CHECKED
                            ? 0
                            : ReadFontPoint();
  }

  int ReadFontPoint() const {
    BOOL translated = FALSE;
    const UINT value = GetDlgItemInt(dialog_, kFontPoint, &translated, FALSE);
    if (!translated)
      return 14;
    return static_cast<int>(std::clamp(value, 8u, 72u));
  }

  void UpdatePreview() {
    ReadDraft();
    const bool endfield = draft_.theme == 1;
    EnableWindow(GetDlgItem(dialog_, kColorMode), endfield);
    EnableWindow(GetDlgItem(dialog_, kLayout), endfield);
    EnableWindow(GetDlgItem(dialog_, kInheritFont), endfield);
    EnableWindow(GetDlgItem(dialog_, kFontPoint),
                 endfield && draft_.font_point != 0);
    EnableWindow(GetDlgItem(dialog_, kContours), endfield);
    EnableWindow(GetDlgItem(dialog_, kLargeFont), endfield);
    if (!preview_)
      return;
    const bool systemDark = IsUserDarkMode();
    const bool previewDark = !endfield || draft_.color_mode == 0
                                 ? systemDark
                                 : draft_.color_mode == 2;
    weasel::UIStyle style = previewDark ? dark_style_ : light_style_;
    weasel::ApplyEndfieldAppearance(style, draft_, systemDark);
    // Fullscreen Weasel layouts size to the whole work area. Preview the
    // same orientation in the sample frame without obstructing dialog input.
    const bool fullscreen =
        style.layout_type == weasel::UIStyle::LAYOUT_VERTICAL_FULLSCREEN ||
        style.layout_type == weasel::UIStyle::LAYOUT_HORIZONTAL_FULLSCREEN ||
        style.layout_type == weasel::UIStyle::LAYOUT_VERTICAL_TEXT_FULLSCREEN;
    SetDlgItemTextW(dialog_, kHint,
                    fullscreen ? L"预览仅展示排版；实际使用时全屏显示。"
                               : L"应用后生效；取消不保存。");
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
    style.client_caps |= weasel::INLINE_PREEDIT_CAPABLE;
    preview_->style() = style;
    preview_->Refresh();
    PositionPreview();
    preview_->Show();
  }

  void PositionPreview() {
    if (!preview_ || !preview_->hwnd() || !preview_host_)
      return;
    const HWND window = preview_->hwnd();
    RECT host{}, panel{};
    if (!GetWindowRect(preview_host_, &host) || !GetWindowRect(window, &panel))
      return;
    InflateRect(&host, -2, -2);
    const LONG width = panel.right - panel.left;
    const LONG height = panel.bottom - panel.top;
    const LONG x =
        host.left + (std::max)(0L, (host.right - host.left - width) / 2);
    const LONG y =
        host.top + (std::max)(0L, (host.bottom - host.top - height) / 2);
    const LONG visible_width = (std::min)(width, host.right - x);
    const LONG visible_height = (std::min)(height, host.bottom - y);
    SetWindowPos(window, nullptr, x, y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (visible_width == width && visible_height == height) {
      SetWindowRgn(window, nullptr, TRUE);
    } else if (HRGN clip = CreateRectRgn(0, 0, visible_width, visible_height)) {
      if (!SetWindowRgn(window, clip, TRUE))
        DeleteObject(clip);
    }
  }

  INT_PTR OnCommand(WORD id, WORD notification) {
    if (id == kOk && notification == BN_CLICKED) {
      ReadDraft();
      committed_ = draft_;
      EndDialog(dialog_, IDOK);
      return TRUE;
    }
    if (id == kCancel && notification == BN_CLICKED) {
      EndDialog(dialog_, IDCANCEL);
      return TRUE;
    }
    if (id == kReset && notification == BN_CLICKED) {
      const weasel::EndfieldAppearance defaults;
      SelectData(GetDlgItem(dialog_, kTheme), defaults.theme);
      SelectData(GetDlgItem(dialog_, kColorMode), defaults.color_mode);
      SelectData(GetDlgItem(dialog_, kLayout), defaults.layout);
      CheckDlgButton(dialog_, kInheritFont, BST_CHECKED);
      CheckDlgButton(dialog_, kContours, BST_CHECKED);
      ReadDraft();
      SetDlgItemInt(dialog_, kFontPoint, EffectiveFontPoint(), FALSE);
      UpdatePreview();
      return TRUE;
    }
    if (id == kLargeFont && notification == BN_CLICKED) {
      CheckDlgButton(dialog_, kInheritFont, BST_UNCHECKED);
      SetDlgItemInt(dialog_, kFontPoint, 24, FALSE);
      UpdatePreview();
      return TRUE;
    }
    if (id == kInheritFont && notification == BN_CLICKED) {
      const bool inherit =
          IsDlgButtonChecked(dialog_, kInheritFont) == BST_CHECKED;
      EnableWindow(GetDlgItem(dialog_, kFontPoint), !inherit);
      if (inherit)
        SetDlgItemInt(dialog_, kFontPoint, EffectiveFontPoint(), FALSE);
      UpdatePreview();
      return TRUE;
    }
    if ((id == kTheme || id == kColorMode || id == kLayout) &&
        notification == CBN_SELCHANGE) {
      UpdatePreview();
      return TRUE;
    }
    if (id == kContours && notification == BN_CLICKED) {
      UpdatePreview();
      return TRUE;
    }
    if (id == kFontPoint && notification == EN_KILLFOCUS) {
      if (IsDlgButtonChecked(dialog_, kInheritFont) != BST_CHECKED)
        SetDlgItemInt(dialog_, kFontPoint, ReadFontPoint(), FALSE);
      UpdatePreview();
      return TRUE;
    }
    return FALSE;
  }

  HWND dialog_ = nullptr;
  HWND preview_host_ = nullptr;
  std::vector<BYTE> template_;
  weasel::UIStyle light_style_;
  weasel::UIStyle dark_style_;
  weasel::EndfieldAppearance committed_;
  weasel::EndfieldAppearance draft_;
  std::unique_ptr<weasel::UI> preview_;
};
