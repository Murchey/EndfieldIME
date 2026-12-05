[CmdletBinding()]
param(
  [string]$Exe = '',
  [string]$SharedDir = '',
  [string]$ProfileRoot = ''
)

$ErrorActionPreference = 'Stop'
$script:Passed = 0
$script:Failed = 0

Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;

public static class EFProgressNative {
  public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);

  [DllImport("user32.dll")]
  public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
  [DllImport("user32.dll")]
  public static extern bool EnumWindows(EnumProc callback, IntPtr lParam);
  [DllImport("user32.dll")]
  public static extern bool EnumChildWindows(IntPtr parent, EnumProc callback, IntPtr lParam);
  [DllImport("user32.dll")]
  public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)]
  public static extern int GetWindowText(IntPtr hWnd, StringBuilder text, int count);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)]
  public static extern int GetClassName(IntPtr hWnd, StringBuilder text, int count);
  [DllImport("user32.dll")]
  public static extern bool IsWindow(IntPtr hWnd);
  [DllImport("user32.dll")]
  public static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll")]
  public static extern bool PostMessage(IntPtr hWnd, uint message, IntPtr wParam, IntPtr lParam);
  [DllImport("user32.dll")]
  public static extern IntPtr SendMessage(IntPtr hWnd, uint message, IntPtr wParam, IntPtr lParam);
  [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageW")]
  public static extern IntPtr SendMessageBuffer(IntPtr hWnd, uint message, IntPtr wParam, StringBuilder value);
  [DllImport("user32.dll")]
  public static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint message, IntPtr wParam,
    IntPtr lParam, uint flags, uint timeout, out IntPtr result);
  [DllImport("user32.dll")]
  public static extern IntPtr GetDlgItem(IntPtr hWnd, int id);
  [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageTimeoutW")]
  public static extern IntPtr SendMessageTimeoutText(IntPtr hWnd, uint message,
    IntPtr wParam, StringBuilder value, uint flags, uint timeout, out IntPtr result);

  [StructLayout(LayoutKind.Sequential)]
  public struct Rect { public int Left, Top, Right, Bottom; }
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr window, out Rect rect);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr window);
  public static bool HasCompleteLayout(IntPtr window) {
    Rect rect;
    if (!GetClientRect(window, out rect)) return false;
    uint dpi = GetDpiForWindow(window);
    return Math.Abs((rect.Right - rect.Left) * 96.0 / dpi - 540) <= 1 &&
           Math.Abs((rect.Bottom - rect.Top) * 96.0 / dpi - 264) <= 1;
  }

  // Find the custom progress window by process and class so localization and
  // the absence of a standard caption never affect automation.
  public static IntPtr FindTopClass(uint processId, string className) {
    IntPtr result = IntPtr.Zero;
    EnumProc callback = delegate(IntPtr hWnd, IntPtr lParam) {
      uint id;
      GetWindowThreadProcessId(hWnd, out id);
      if (id != processId) return true;
      StringBuilder cls = new StringBuilder(128);
      GetClassName(hWnd, cls, cls.Capacity);
      if (cls.ToString() == className) {
        result = hWnd;
        return false;
      }
      return true;
    };
    EnumWindows(callback, IntPtr.Zero);
    return result;
  }

  public static IntPtr FindTop(uint processId, string text, bool exact) {
    IntPtr result = IntPtr.Zero;
    EnumProc callback = delegate(IntPtr hWnd, IntPtr lParam) {
      uint id;
      GetWindowThreadProcessId(hWnd, out id);
      StringBuilder title = new StringBuilder(512);
      GetWindowText(hWnd, title, title.Capacity);
      string value = title.ToString();
      if (id == processId && (exact ? value == text : value.Contains(text))) {
        result = hWnd;
        return false;
      }
      return true;
    };
    EnumWindows(callback, IntPtr.Zero);
    return result;
  }

  public static IntPtr FindChild(IntPtr parent, string className, string text) {
    IntPtr result = IntPtr.Zero;
    EnumProc callback = delegate(IntPtr hWnd, IntPtr lParam) {
      StringBuilder cls = new StringBuilder(128);
      GetClassName(hWnd, cls, cls.Capacity);
      StringBuilder title = new StringBuilder(512);
      GetWindowText(hWnd, title, title.Capacity);
      if ((className.Length == 0 || cls.ToString() == className) &&
          (text.Length == 0 || title.ToString() == text)) {
        result = hWnd;
        return false;
      }
      return true;
    };
    EnumChildWindows(parent, callback, IntPtr.Zero);
    return result;
  }

  public static IntPtr FindButton(IntPtr parent, string text) {
    IntPtr result = IntPtr.Zero;
    EnumProc callback = delegate(IntPtr hWnd, IntPtr lParam) {
      StringBuilder title = new StringBuilder(512);
      GetWindowText(hWnd, title, title.Capacity);
      if (title.ToString() == text) {
        result = hWnd;
        return false;
      }
      return true;
    };
    EnumChildWindows(parent, callback, IntPtr.Zero);
    return result;
  }

  // Reads the progress window's status label. WM_GETTEXT is sent with a
  // timeout so a stalled window can never block the test run itself.
  public static string StatusText(IntPtr progress) {
    IntPtr status = GetDlgItem(progress, 4201);
    if (status == IntPtr.Zero) return string.Empty;
    StringBuilder buffer = new StringBuilder(1024);
    IntPtr result;
    if (SendMessageTimeoutText(status, 0x000D, (IntPtr)1024, buffer, 0, 1000,
                               out result) == IntPtr.Zero)
      return string.Empty;
    return buffer.ToString();
  }

  public static bool Answers(IntPtr window, uint timeoutMs) {
    IntPtr result;
    IntPtr value = SendMessageTimeout(window, 0, IntPtr.Zero, IntPtr.Zero, 0, timeoutMs, out result);
    return value != IntPtr.Zero;
  }
}
'@

try { [void][EFProgressNative]::SetProcessDpiAwarenessContext([IntPtr](-2)) } catch { }

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $Exe) { $Exe = Join-Path $root 'test/UI-verification/out/settings/settings_preview.exe' }
if (-not $SharedDir) { $SharedDir = Join-Path $root 'output/bundled-data' }
if (-not $ProfileRoot) { $ProfileRoot = Join-Path $root 'dist/install-progress-test' }
$Exe = (Resolve-Path $Exe).Path
$SharedDir = (Resolve-Path $SharedDir).Path
if (-not (Test-Path (Join-Path $SharedDir 'default.yaml'))) {
  throw "Shared data has no default.yaml: $SharedDir"
}
$ProfileRoot = [IO.Path]::GetFullPath($ProfileRoot)
if ($ProfileRoot -eq [IO.Path]::GetFullPath($root) -or
    $ProfileRoot -eq [IO.Path]::GetPathRoot($ProfileRoot)) {
  throw "Refusing to use an unsafe ProfileRoot: $ProfileRoot"
}
New-Item -ItemType Directory -Path $ProfileRoot -Force | Out-Null
$RunRoot = Join-Path $ProfileRoot ('run-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $RunRoot -Force | Out-Null

function Write-Pass([string]$Message) { Write-Host ('PASS ' + $Message); $script:Passed++ }
function Write-Fail([string]$Message) { Write-Host ('FAIL ' + $Message); $script:Failed++ }

function Wait-Until([scriptblock]$Probe, [int]$TimeoutMs, [string]$What) {
  $deadline = [DateTime]::UtcNow.AddMilliseconds($TimeoutMs)
  do {
    $value = & $Probe
    if ($value -is [bool]) {
      if ($value) { return $value }
    } elseif ($null -ne $value -and $value -ne [IntPtr]::Zero) {
      return $value
    }
    Start-Sleep -Milliseconds 60
  } while ([DateTime]::UtcNow -lt $deadline)
  throw ('Timed out waiting for ' + $What)
}

function New-Profile([string]$Name) {
  $path = Join-Path $RunRoot $Name
  New-Item -ItemType Directory -Path $path -Force | Out-Null
  return $path
}

function Start-Picker([string]$Profile, [hashtable]$Environment) {
  $info = New-Object System.Diagnostics.ProcessStartInfo
  $info.FileName = $Exe
  $info.Arguments = '"' + $SharedDir + '" "' + $Profile + '" --install'
  $info.UseShellExecute = $false
  foreach ($key in $Environment.Keys) {
    $info.EnvironmentVariables[$key] = $Environment[$key]
  }
  $process = New-Object System.Diagnostics.Process
  $process.StartInfo = $info
  [void]$process.Start()
  $window = Wait-Until {
    [EFProgressNative]::FindTop([uint32]$process.Id, 'EndfieldIME | 安装输入方案', $true)
  } 15000 'install picker window'
  $button = Wait-Until {
    [EFProgressNative]::FindChild($window, 'Button', '安装所选方案')
  } 5000 'install button'
  return @{ Process = $process; Window = $window; Button = $button }
}

function Stop-TestProcess($Process) {
  if ($null -eq $Process) { return }
  try {
    if (-not $Process.HasExited) {
      $Process.Kill()
      [void]$Process.WaitForExit(3000)
    }
  } catch { }
  $Process.Dispose()
}

function Get-SavedSchemas([string]$Profile) {
  $path = Join-Path $Profile 'default.custom.yaml'
  if (-not (Test-Path $path)) { return @() }
  $text = Get-Content -Path $path -Raw
  $ids = @()
  foreach ($match in [regex]::Matches($text, 'schema:[ \t]*([A-Za-z0-9_]+)')) {
    $ids += $match.Groups[1].Value
  }
  return $ids
}

function Assert-Value([string]$Label, $Actual, $Expected) {
  if ($Actual -eq $Expected) {
    Write-Pass ($Label + ' (' + $Actual + ')')
  } else {
    Write-Fail ($Label + ': expected ' + $Expected + ' actual ' + $Actual)
  }
}

Write-Host "Exe: $Exe"
Write-Host "Shared: $SharedDir"
Write-Host "Run profiles: $RunRoot"

# ---------------------------------------------------------------------------
# 1. Choosing schemes shows a responsive progress window with real stages.
$profile = New-Profile 'stages'
$state = $null
try {
  $state = Start-Picker $profile @{ ENDFIELD_TEST_SLOW_DEPLOY = '1' }
  [void][EFProgressNative]::PostMessage($state.Button, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)

  $progress = Wait-Until {
    [EFProgressNative]::FindTopClass([uint32]$state.Process.Id, 'EndfieldDeployProgressWindow')
  } 10000 'deployment progress window'
  Write-Pass 'picker install opens the deployment progress window'
  Assert-Value 'progress window is visible' ([EFProgressNative]::IsWindowVisible($progress)) $true
  Assert-Value 'progress window answers while Rime runs' ([EFProgressNative]::Answers($progress, 1000)) $true

  $seen = New-Object System.Collections.Generic.HashSet[string]
  $deadline = [DateTime]::UtcNow.AddSeconds(20)
  do {
    $status = [EFProgressNative]::StatusText($progress)
    if ($status.Length -gt 0) { [void]$seen.Add($status) }
    Start-Sleep -Milliseconds 50
  } while (-not $state.Process.HasExited -and [DateTime]::UtcNow -lt $deadline)

  if (-not $state.Process.WaitForExit(15000)) { throw 'install picker did not exit after deploy' }
  Assert-Value 'successful deployment exits the installer with 0' $state.Process.ExitCode 0
  Assert-Value 'progress window is gone after success' ([EFProgressNative]::IsWindow($progress)) $false
  $expected = @('正在编译并部署输入方案', '正在恢复输入服务')
  foreach ($stage in $expected) {
    Assert-Value ('real stage was shown: ' + $stage) ($seen.Contains($stage)) $true
  }
  $saved = @(Get-SavedSchemas $profile)
  Assert-Value 'chosen schemes were saved' ($saved.Count -ge 1) $true
} finally {
  Stop-TestProcess $state.Process
}

# ---------------------------------------------------------------------------
# 2. A failed deployment keeps the window up, offers a retry, and retrying
#    reuses the same window until it succeeds.
$profile = New-Profile 'retry'
$state = $null
try {
  $state = Start-Picker $profile @{
    ENDFIELD_TEST_SLOW_DEPLOY = '1'
    ENDFIELD_TEST_FAIL_DEPLOY_ONCE = '1'
  }
  [void][EFProgressNative]::PostMessage($state.Button, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)

  $progress = Wait-Until {
    [EFProgressNative]::FindTopClass([uint32]$state.Process.Id, 'EndfieldDeployProgressWindow')
  } 10000 'deployment progress window'
  # The failure prompt is a standard message box, so its caption is stored
  # normally and can be matched from outside the process.
  # Named $failurePrompt, not $failed: variable names are case-insensitive, so
  # a script-scope $failed would silently overwrite the $script:Failed counter.
  $failurePrompt = Wait-Until {
    [EFProgressNative]::FindTop([uint32]$state.Process.Id, '部署失败', $true)
  } 15000 'failure prompt'
  Write-Pass 'failed deployment offers a retry prompt'
  Assert-Value 'progress window stays up under the failure prompt' ([EFProgressNative]::IsWindow($progress)) $true
  Assert-Value 'progress window still answers during the prompt' ([EFProgressNative]::Answers($progress, 1000)) $true

  # IDRETRY = 4. Posting keeps this script from blocking in the modal prompt.
  [void][EFProgressNative]::PostMessage($failurePrompt, 0x0111, [IntPtr]4, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 250
  Assert-Value 'retry keeps the same progress window' ([EFProgressNative]::IsWindow($progress)) $true

  if (-not $state.Process.WaitForExit(30000)) { throw 'install picker did not exit after retry' }
  Assert-Value 'retried deployment exits the installer with 0' $state.Process.ExitCode 0
  $saved = @(Get-SavedSchemas $profile)
  Assert-Value 'retried deployment saved the schemes' ($saved.Count -ge 1) $true
} finally {
  Stop-TestProcess $state.Process
}

# ---------------------------------------------------------------------------
# 3. The skipped-picker path deploys under the same window without an owner.
$profile = New-Profile 'skip'
$state = $null
try {
  $info = New-Object System.Diagnostics.ProcessStartInfo
  $info.FileName = $Exe
  $info.Arguments = '"' + $SharedDir + '" "' + $profile + '" --install-skip'
  $info.UseShellExecute = $false
  $info.EnvironmentVariables['ENDFIELD_TEST_SLOW_DEPLOY'] = '1'
  $process = New-Object System.Diagnostics.Process
  $process.StartInfo = $info
  [void]$process.Start()
  $state = @{ Process = $process }

  $progress = Wait-Until {
    [EFProgressNative]::FindTopClass([uint32]$process.Id, 'EndfieldDeployProgressWindow')
  } 10000 'skipped-picker progress window'
  Write-Pass 'skipped picker shows the deployment progress window'
  Assert-Value 'skip progress window is visible' ([EFProgressNative]::IsWindowVisible($progress)) $true
  Assert-Value 'skip progress footer fits at the current display DPI' ([EFProgressNative]::HasCompleteLayout($progress)) $true
  Assert-Value 'skip progress window answers' ([EFProgressNative]::Answers($progress, 1000)) $true

  if (-not $process.WaitForExit(20000)) { throw 'skip deployment did not finish' }
  Assert-Value 'skip deployment exits with 0' $process.ExitCode 0
  Assert-Value 'skip progress window is gone' ([EFProgressNative]::IsWindow($progress)) $false
} finally {
  Stop-TestProcess $state.Process
}

Write-Host ''
Write-Host ("Result: " + $script:Passed + " passed, " + $script:Failed + " failed")
if ($script:Failed -ne 0) { exit 1 }
exit 0
