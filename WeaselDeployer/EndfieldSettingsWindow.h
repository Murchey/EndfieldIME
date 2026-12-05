#pragma once

#include "ManagementCenter.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace weasel::deployer {

// Visual tokens the progress window takes from the window it covers (or from
// the saved Endfield appearance when there is no owner). The progress window
// paints itself on a dedicated UI thread, so it owns fonts and brushes and
// never borrows a GDI object from the settings window.
struct DeployProgressTheme {
  COLORREF paper = RGB(0xf4, 0xf4, 0xf2);
  COLORREF panel = RGB(0xff, 0xff, 0xff);
  COLORREF ink = RGB(0x16, 0x16, 0x16);
  COLORREF ink2 = RGB(0x5c, 0x5c, 0x5c);
  COLORREF rule = RGB(0xd9, 0xd9, 0xd6);
  COLORREF chip = RGB(0xe4, 0xe4, 0xe0);
  COLORREF signal = RGB(0xff, 0xfa, 0x00);
  COLORREF onSignal = RGB(0x16, 0x16, 0x16);
  std::wstring latin_face;
  UINT dpi = 96;
  bool dark = false;
  bool high_contrast = false;
  bool animate = true;
};

// Handle for the visible progress window. Stages published here are real:
// either the caller's own step or a stage reported by the deployment
// transaction on this thread. There is no fabricated percentage.
class DeployProgressSession {
 public:
  // |index|/|total| are real step counts when the caller supplies them; zero
  // keeps the previous values.
  void Stage(const std::wstring& text, int index = 0, int total = 0);
  void Fail(const std::wstring& detail);

  // Opaque implementation state; visible only so the window procedure in the
  // translation unit can use it.
  struct State;

 private:
  friend int RunWithDeployProgress(
      HWND owner,
      const DeployProgressTheme& theme,
      const std::wstring& heading,
      const std::function<int(DeployProgressSession&)>& work);
  std::shared_ptr<State> state_;
};

// Resolved from the saved Endfield appearance and the system theme; used when
// the caller has no settings palette (the skipped-picker installation path).
DeployProgressTheme CurrentDeployProgressTheme();

// Runs |work| on the calling thread while the native progress window lives on
// its own UI thread. The window stays responsive and animates during the
// synchronous deployment, and is closed before this returns. Returns |work|'s
// value. Throwing work still closes the window.
int RunWithDeployProgress(
    HWND owner,
    const DeployProgressTheme& theme,
    const std::wstring& heading,
    const std::function<int(DeployProgressSession&)>& work);

// Native, modal settings window. The caller owns Rime initialization; every
// mutating action goes through the supplied callbacks.
INT_PTR ShowEndfieldSettings(HWND owner,
                             const ManagementCenterCallbacks& callbacks,
                             SettingsPage initial_page);

// Native, modal installation picker: input scheme selection only. No
// navigation, no appearance editing, no classic preference dialogs. Returns
// IDOK when the checked schemes were applied and the workspace deployed.
// IDCANCEL means the user skipped the selection; installation must continue
// with the existing (or bundled default) schemes. |selected| receives the
// applied scheme ids, empty when nothing was applied (no scheme available).
// The caller owns Rime initialization and any remaining deployment.
INT_PTR ShowEndfieldInstallPicker(HWND owner,
                                  const ManagementCenterCallbacks& callbacks,
                                  std::vector<std::string>* selected);

}  // namespace weasel::deployer
