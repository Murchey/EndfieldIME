param(
  [string]$Executable="test/UI-verification/out/stats/stats_preview.exe",
  [string]$Arguments="",
  [string]$DataDir="",
  [string]$Mode="--seed",
  [string]$Theme="light",
  [string]$Target="dist/ui-review/stats-light.png",
  [int]$ResizeWidth=0,
  [int]$ResizeHeight=0
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class EFStatsCapture {
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc p, IntPtr l);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint id);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 public delegate bool EnumProc(IntPtr h, IntPtr l);
 public struct RECT { public int left, top, right, bottom; }
 public struct POINT { public int x, y; }
}
'@
[EFStatsCapture]::SetThreadDpiAwarenessContext([IntPtr](-4)) | Out-Null
if($DataDir -ne "") { $Arguments = '"' + $DataDir + '" ' + $Mode }
$env:ENDFIELD_STATS_THEME=$Theme
$exe=(Resolve-Path $Executable).Path
$process=New-Object System.Diagnostics.Process
$process.StartInfo.FileName=$exe
$process.StartInfo.Arguments=$Arguments
$process.StartInfo.UseShellExecute=$false
$process.StartInfo.WorkingDirectory=(Get-Location).Path
[void]$process.Start()
try {
  $h=[IntPtr]::Zero
  for($i=0;$i -lt 100 -and $h -eq [IntPtr]::Zero;$i++) {
    Start-Sleep -Milliseconds 100
    $process.Refresh()
    $h=$process.MainWindowHandle
  }
  if($h -eq [IntPtr]::Zero) { throw "No window, exited=$($process.HasExited)" }
  Start-Sleep -Milliseconds 300
  if($ResizeWidth -gt 0) {
    [void][EFStatsCapture]::SetWindowPos($h,[IntPtr]::Zero,60,60,$ResizeWidth,$ResizeHeight,0x0002 -bor 0x0004 -bor 0x0010)
    Start-Sleep -Milliseconds 500
  }
  $client=New-Object EFStatsCapture+RECT
  [void][EFStatsCapture]::GetClientRect($h,[ref]$client)
  $w=$client.right-$client.left; $hh=$client.bottom-$client.top
  $bitmap=New-Object System.Drawing.Bitmap($w,$hh)
  $graphics=[System.Drawing.Graphics]::FromImage($bitmap)
  $dc=$graphics.GetHdc()
  $ok=[EFStatsCapture]::PrintWindow($h,$dc,1)
  $graphics.ReleaseHdc($dc)
  if(-not $ok) { throw "PrintWindow top-level failed" }

  $origin=New-Object EFStatsCapture+POINT
  [void][EFStatsCapture]::ClientToScreen($h,[ref]$origin)
  $children=New-Object System.Collections.Generic.List[IntPtr]
  $pidTarget=$process.Id
  $callback=[EFStatsCapture+EnumProc]{param($ch,$l)
    $id=0; [void][EFStatsCapture]::GetWindowThreadProcessId($ch,[ref]$id)
    if($id -eq $pidTarget -and [EFStatsCapture]::IsWindowVisible($ch)) { $children.Add($ch) }
    return $true }
  [void][EFStatsCapture]::EnumChildWindows($h,$callback,[IntPtr]::Zero)
  foreach($ch in $children) {
    $wr=New-Object EFStatsCapture+RECT
    if(-not [EFStatsCapture]::GetWindowRect($ch,[ref]$wr)) { continue }
    $cw=$wr.right-$wr.left; $chh=$wr.bottom-$wr.top
    if($cw -le 0 -or $chh -le 0) { continue }
    $layer=New-Object System.Drawing.Bitmap($cw,$chh)
    $lg=[System.Drawing.Graphics]::FromImage($layer)
    $ldc=$lg.GetHdc()
    $childOk=[EFStatsCapture]::PrintWindow($ch,$ldc,0)
    $lg.ReleaseHdc($ldc)
    if($childOk) {
      $graphics.DrawImageUnscaled($layer,($wr.left-$origin.x),($wr.top-$origin.y))
    }
    $lg.Dispose(); $layer.Dispose()
  }
  New-Item -ItemType Directory -Force (Split-Path $Target) | Out-Null
  $bitmap.Save((Join-Path (Get-Location) $Target),[System.Drawing.Imaging.ImageFormat]::Png)
  $graphics.Dispose(); $bitmap.Dispose()
  Write-Output "$Target captured $($w)x$($hh) hwnd=$h children=$($children.Count)"
} finally {
  if(-not $process.HasExited) {
    [void][EFStatsCapture]::PostMessage($process.MainWindowHandle,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    if(-not $process.HasExited) { $process.Kill() }
  }
  $process.Dispose()
}
