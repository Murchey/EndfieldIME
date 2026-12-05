# TestFullscreenFocus

Regression harness for the candidate panel's activation behaviour over a
borderless full-screen native host.

It verifies, across Create, Update, UpdateInputPosition, Refresh, Show,
repeated reposition/refresh, theme refresh, mouse activation messages, Hide and
Destroy:

- the host keeps the active window and (when the desktop has a foreground
  window) the system foreground;
- the panel keeps WS_EX_NOACTIVATE and answers WM_MOUSEACTIVATE with
  MA_NOACTIVATE;
- an owned popup is re-parented to the current host window when the host is
  replaced, instead of keeping a stale owner;
- the hidden-owner status-window path does not activate the game host;
- the embedded settings preview is not promoted to WS_EX_TOPMOST by
  _Reposition;
- the full-screen candidate layout covers the screen without taking
  activation.

The harness runs on a private desktop by default so it never touches the
interactive desktop or a running game. On such a desktop there is no system
foreground window; the observable contract is the per-thread active/focus
window. When the harness is run where a foreground window can be established,
it asserts the system foreground too.

## Usage

    powershell -NoProfile -ExecutionPolicy Bypass -File test\TestFullscreenFocus\run-focus-tests.ps1

Pass -OutDir to redirect build output. The harness does not run in a real
commercial game; it is an isolated window/activation test.

## Codes

- 0: all checks passed
- 100+: setup failed (COM, D3D/D2D, class registration)
- other non-zero: number of failed checks
