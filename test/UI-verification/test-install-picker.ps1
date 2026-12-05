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

public static class PickerTestNative {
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
  public static extern IntPtr SendMessage(IntPtr hWnd, uint message, IntPtr wParam, IntPtr lParam);
  [DllImport("user32.dll")]
  public static extern bool PostMessage(IntPtr hWnd, uint message, IntPtr wParam, IntPtr lParam);
  [DllImport("user32.dll")]
  public static extern IntPtr GetDlgItem(IntPtr hWnd, int id);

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

  public static int[] ItemRect(IntPtr list, int index) {
    IntPtr buffer = Marshal.AllocHGlobal(16);
    try {
      Marshal.WriteInt32(buffer, 0);
      int ok = (int)SendMessage(list, 0x0198, (IntPtr)index, buffer);
      return new int[] {
        Marshal.ReadInt32(buffer, 0), Marshal.ReadInt32(buffer, 4),
        Marshal.ReadInt32(buffer, 8), Marshal.ReadInt32(buffer, 12), ok
      };
    } finally {
      Marshal.FreeHGlobal(buffer);
    }
  }

  public static int Count(IntPtr list) {
    return (int)SendMessage(list, 0x018B, IntPtr.Zero, IntPtr.Zero);
  }

  public static int CurSel(IntPtr list) {
    return (int)SendMessage(list, 0x0188, IntPtr.Zero, IntPtr.Zero);
  }
}
'@

# Posting mouse coordinates from a DPI-unaware PowerShell would be scaled by the
# OS on the way to the per-monitor-aware dialog. Make this process aware first so
# the coordinates below are the same client pixels that LB_GETITEMRECT returns.
try {
  [void][PickerTestNative]::SetProcessDpiAwarenessContext([IntPtr](-2))
} catch {
  # Older Windows builds do not export the API; coordinates still work at 96 DPI.
}

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $Exe) {
  $Exe = Join-Path $root 'test/UI-verification/out/settings/settings_preview.exe'
}
if (-not $SharedDir) {
  $SharedDir = Join-Path $root 'output/bundled-data'
}
if (-not $ProfileRoot) {
  $ProfileRoot = Join-Path $root 'dist/picker-click-test'
}

$Exe = (Resolve-Path $Exe).Path
$SharedDir = (Resolve-Path $SharedDir).Path
if (-not (Test-Path (Join-Path $SharedDir 'default.yaml'))) {
  throw "Shared data has no default.yaml: $SharedDir"
}

# Never delete a caller-supplied root. Each run creates a fresh, uniquely named
# directory below it instead, so repeated runs cannot collide with older Rime
# logs or with unrelated files someone pointed ProfileRoot at.
$ProfileRoot = [IO.Path]::GetFullPath($ProfileRoot)
if ($ProfileRoot -eq [IO.Path]::GetFullPath($root) -or
    $ProfileRoot -eq [IO.Path]::GetPathRoot($ProfileRoot)) {
  throw "Refusing to use an unsafe ProfileRoot: $ProfileRoot"
}
New-Item -ItemType Directory -Path $ProfileRoot -Force | Out-Null
$RunRoot = Join-Path $ProfileRoot ('run-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $RunRoot -Force | Out-Null

function Write-Pass([string]$Message) {
  Write-Host ('PASS ' + $Message)
  $script:Passed++
}

function Write-Fail([string]$Message) {
  Write-Host ('FAIL ' + $Message)
  $script:Failed++
}

function New-Profile([string]$Name) {
  $path = Join-Path $RunRoot $Name
  New-Item -ItemType Directory -Path $path -Force | Out-Null
  return $path
}

function Wait-Until([scriptblock]$Probe, [int]$TimeoutMs, [string]$What) {
  $deadline = [DateTime]::UtcNow.AddMilliseconds($TimeoutMs)
  do {
    $value = & $Probe
    if ($value -is [bool]) {
      if ($value) { return $value }
    } elseif ($null -ne $value -and $value -ne [IntPtr]::Zero) {
      return $value
    }
    Start-Sleep -Milliseconds 100
  } while ([DateTime]::UtcNow -lt $deadline)
  throw ('Timed out waiting for ' + $What)
}

function Start-Picker([string]$Profile) {
  $info = New-Object System.Diagnostics.ProcessStartInfo
  $info.FileName = $Exe
  $info.Arguments = '"' + $SharedDir + '" "' + $Profile + '" --install'
  $info.UseShellExecute = $false
  $process = New-Object System.Diagnostics.Process
  $process.StartInfo = $info
  [void]$process.Start()
  $window = Wait-Until {
    [PickerTestNative]::FindTop([uint32]$process.Id, 'EndfieldIME | 安装输入方案', $true)
  } 15000 'install picker window'
  $list = Wait-Until {
    [PickerTestNative]::FindChild($window, 'ListBox', '')
  } 5000 'install picker schema list'
  $button = Wait-Until {
    [PickerTestNative]::FindChild($window, 'Button', '安装所选方案')
  } 5000 'install button'
  return @{ Process = $process; Window = $window; List = $list; Button = $button }
}

function Start-Settings([string]$Profile) {
  $info = New-Object System.Diagnostics.ProcessStartInfo
  $info.FileName = $Exe
  $info.Arguments = '"' + $SharedDir + '" "' + $Profile + '" --show'
  $info.UseShellExecute = $false
  $info.EnvironmentVariables['ENDFIELD_SETTINGS_THEME'] = 'light'
  $process = New-Object System.Diagnostics.Process
  $process.StartInfo = $info
  [void]$process.Start()
  $window = Wait-Until {
    [PickerTestNative]::FindTop([uint32]$process.Id, 'EndfieldIME | 设置', $true)
  } 15000 'settings window'
  return @{ Process = $process; Window = $window }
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

function Get-Row($List, [int]$Index) {
  $rect = [PickerTestNative]::ItemRect($List, $Index)
  if ($rect[4] -eq 0) {
    throw ('List item ' + $Index + ' has no rectangle')
  }
  return [pscustomobject]@{
    Left = $rect[0]
    Top = $rect[1]
    Right = $rect[2]
    Bottom = $rect[3]
    Y = [int](($rect[1] + $rect[3]) / 2)
  }
}

function Send-ClientClick($List, [int]$X, [int]$Y) {
  # Native down/up, asynchronous. SendMessage would block inside the list box's
  # default capture loop until button-up, which is exactly what this test must
  # avoid when it emulates a real click.
  $lparam = [IntPtr](($Y -shl 16) -bor ($X -band 0xffff))
  [void][PickerTestNative]::PostMessage($List, 0x0201, [IntPtr]1, $lparam)
  Start-Sleep -Milliseconds 50
  [void][PickerTestNative]::PostMessage($List, 0x0202, [IntPtr]0, $lparam)
  Start-Sleep -Milliseconds 200
}

function Send-ClientDoubleClick($List, [int]$X, [int]$Y) {
  $lparam = [IntPtr](($Y -shl 16) -bor ($X -band 0xffff))
  [void][PickerTestNative]::PostMessage($List, 0x0201, [IntPtr]1, $lparam)
  Start-Sleep -Milliseconds 40
  [void][PickerTestNative]::PostMessage($List, 0x0202, [IntPtr]0, $lparam)
  Start-Sleep -Milliseconds 40
  [void][PickerTestNative]::PostMessage($List, 0x0203, [IntPtr]1, $lparam)
  Start-Sleep -Milliseconds 40
  [void][PickerTestNative]::PostMessage($List, 0x0202, [IntPtr]0, $lparam)
  Start-Sleep -Milliseconds 250
}

function Send-Space($List) {
  [void][PickerTestNative]::PostMessage($List, 0x0100, [IntPtr]0x20, [IntPtr]0)
  Start-Sleep -Milliseconds 40
  [void][PickerTestNative]::PostMessage($List, 0x0101, [IntPtr]0x20, [IntPtr]0)
  Start-Sleep -Milliseconds 200
}

function Invoke-Install($State) {
  # BM_CLICK is posted because SendMessage would block until the dialog closes
  # and the result is already observed through WaitForExit.
  [void][PickerTestNative]::PostMessage($State.Button, 0x00F5, [IntPtr]0, [IntPtr]0)
  if (-not $State.Process.WaitForExit(30000)) {
    throw 'install picker did not exit after install'
  }
  return $State.Process.ExitCode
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

function Assert-Set([string]$Label, $Actual, $Expected) {
  $left = @($Actual | Sort-Object) -join ','
  $right = @($Expected | Sort-Object) -join ','
  if ($left -eq $right) {
    Write-Pass $Label
  } else {
    Write-Fail ($Label + ': expected [' + $right + '] actual [' + $left + ']')
  }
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
# Baseline: install every preselected schema. Its order is the list order.
$baselineProfile = New-Profile 'baseline'
$baselineState = $null
try {
  $baselineState = Start-Picker $baselineProfile
  [void](Invoke-Install $baselineState)
} finally {
  Stop-TestProcess $baselineState.Process
}
$baseline = @(Get-SavedSchemas $baselineProfile)
if ($baseline.Count -lt 3) {
  throw ('Baseline selection has only ' + $baseline.Count + ' schemas')
}
Write-Host ('Baseline schemas: ' + ($baseline -join ', '))

# ---------------------------------------------------------------------------
# 1. Whole-row click in the install picker toggles exactly that row.
$profile = New-Profile 'row-click'
$state = $null
try {
  $state = Start-Picker $profile
  $row = Get-Row $state.List 0
  Send-ClientClick $state.List ($row.Left + [int](($row.Right - $row.Left) * 0.6)) $row.Y
  [void](Invoke-Install $state)
} finally {
  Stop-TestProcess $state.Process
}
Assert-Set 'picker whole-row click removes the clicked schema' (Get-SavedSchemas $profile) ($baseline | Where-Object { $_ -ne $baseline[0] })

# ---------------------------------------------------------------------------
# 2. Keyboard Space toggles the selected row.
$profile = New-Profile 'space'
$state = $null
try {
  $state = Start-Picker $profile
  [void][PickerTestNative]::SendMessage($state.List, 0x0186, [IntPtr]2, [IntPtr]0)
  Start-Sleep -Milliseconds 100
  Send-Space $state.List
  [void](Invoke-Install $state)
} finally {
  Stop-TestProcess $state.Process
}
Assert-Set 'picker Space toggles the selected schema' (Get-SavedSchemas $profile) ($baseline | Where-Object { $_ -ne $baseline[2] })

# ---------------------------------------------------------------------------
# 3. Double click is sensible: it toggles once, not twice.
$profile = New-Profile 'double-click'
$state = $null
try {
  $state = Start-Picker $profile
  $row = Get-Row $state.List 3
  Send-ClientDoubleClick $state.List ($row.Left + [int](($row.Right - $row.Left) * 0.6)) $row.Y
  [void](Invoke-Install $state)
} finally {
  Stop-TestProcess $state.Process
}
Assert-Set 'picker double click changes the row once' (Get-SavedSchemas $profile) ($baseline | Where-Object { $_ -ne $baseline[3] })

# ---------------------------------------------------------------------------
# 4. The last remaining schema cannot be removed.
$profile = New-Profile 'last-schema'
$state = $null
try {
  $state = Start-Picker $profile
  for ($i = 0; $i -lt $baseline.Count - 1; $i++) {
    [void][PickerTestNative]::SendMessage($state.List, 0x0186, [IntPtr]$i, [IntPtr]0)
    Start-Sleep -Milliseconds 40
    Send-Space $state.List
  }
  $last = $baseline.Count - 1
  [void][PickerTestNative]::SendMessage($state.List, 0x0186, [IntPtr]$last, [IntPtr]0)
  Start-Sleep -Milliseconds 40
  Send-Space $state.List
  [void](Invoke-Install $state)
} finally {
  Stop-TestProcess $state.Process
}
$kept = @(Get-SavedSchemas $profile)
Assert-Value 'picker guard keeps one schema' $kept.Count 1
Assert-Set 'picker guard keeps the last schema' $kept @($baseline[$last])

# ---------------------------------------------------------------------------
# 5. Settings schema list: clicking the checkbox toggles it, clicking the row
#    body still selects, Space toggles, and Apply persists the result.
$profile = New-Profile 'settings'
$seed = $null
try {
  $seed = Start-Picker $profile
  [void](Invoke-Install $seed)
} finally {
  Stop-TestProcess $seed.Process
}
$seeded = @(Get-SavedSchemas $profile)
if ($seeded.Count -ne $baseline.Count) {
  throw 'Settings seed selection does not match baseline'
}

$settings = $null
try {
  $settings = Start-Settings $profile
  $nav = Wait-Until {
    [PickerTestNative]::FindChild($settings.Window, 'Button', '方案与导入')
  } 5000 'schemas navigation button'
  [void][PickerTestNative]::SendMessage($nav, 0x00F5, [IntPtr]0, [IntPtr]0)
  Start-Sleep -Milliseconds 500
  $list = [PickerTestNative]::GetDlgItem($settings.Window, 3100)
  [void](Wait-Until {
    if ([PickerTestNative]::Count($list) -ge $seeded.Count) { return $true }
    return $false
  } 10000 'settings schema list contents')
  $apply = Wait-Until {
    [PickerTestNative]::FindChild($settings.Window, 'Button', '应用方案')
  } 5000 'apply button'

  $row1 = Get-Row $list 1
  $checkboxX = $row1.Left + [int](($row1.Bottom - $row1.Top) / 3)
  Send-ClientClick $list $checkboxX $row1.Y
  Assert-Value 'settings checkbox click selects the row' ([PickerTestNative]::CurSel($list)) 1

  $row2 = Get-Row $list 2
  $labelX = $row2.Left + [int](($row2.Right - $row2.Left) * 0.6)
  Send-ClientClick $list $labelX $row2.Y
  Assert-Value 'settings row-body click still selects the row' ([PickerTestNative]::CurSel($list)) 2

  Send-Space $list

  [void][PickerTestNative]::PostMessage($apply, 0x00F5, [IntPtr]0, [IntPtr]0)
  $confirm = Wait-Until {
    [PickerTestNative]::FindTop([uint32]$settings.Process.Id, '确认应用方案', $false)
  } 5000 'apply confirmation'
  [void][PickerTestNative]::PostMessage($confirm, 0x0111, [IntPtr]6, [IntPtr]0)
  Start-Sleep -Milliseconds 2500

  $expected = @($seeded | Where-Object { $_ -ne $seeded[1] -and $_ -ne $seeded[2] })
  Assert-Set 'settings checkbox + Space persist two unchecked schemas' (Get-SavedSchemas $profile) $expected

  [void][PickerTestNative]::PostMessage($settings.Window, 0x0010, [IntPtr]0, [IntPtr]0)
  if (-not $settings.Process.WaitForExit(5000)) {
    Write-Fail 'settings window did not close'
  } else {
    Write-Pass 'settings window closed without a dirty prompt'
  }
} finally {
  Stop-TestProcess $settings.Process
}

Write-Host ''
Write-Host ("Result: " + $script:Passed + " passed, " + $script:Failed + " failed")
if ($script:Failed -ne 0) {
  exit 1
}
exit 0
