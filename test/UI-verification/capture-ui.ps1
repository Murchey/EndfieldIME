param([string]$Executable="output/WeaselDeployer.exe", [string]$Arguments="/manage", [string]$Theme="light", [string]$Page="appearance", [string]$Target="dist/ui-review/settings-light.png", [switch]$Candidate, [int]$ResizeWidth=0, [int]$ResizeHeight=0)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices; using System.Text;
public static class EFVisualCapture {
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h,out RECT r);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h,IntPtr dc,uint flags);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int cx,int cy,uint flags);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p,IntPtr l);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint id);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h,StringBuilder text,int n);
 public delegate bool EnumProc(IntPtr h,IntPtr l);
 public struct RECT {public int left,top,right,bottom;}
}
'@
[EFVisualCapture]::SetThreadDpiAwarenessContext([IntPtr](-4)) | Out-Null
$env:ENDFIELD_SETTINGS_THEME=$Theme; $env:ENDFIELD_SETTINGS_PAGE=$Page
$process=New-Object System.Diagnostics.Process
$process.StartInfo.FileName=(Resolve-Path $Executable).Path
$process.StartInfo.Arguments=$Arguments
$process.StartInfo.UseShellExecute=$false
$process.StartInfo.WorkingDirectory=(Get-Location).Path
[void]$process.Start()
try {
 Start-Sleep -Milliseconds 800
 $script:windows=New-Object System.Collections.Generic.List[IntPtr]
 $pidToCapture=$process.Id
 $callback=[EFVisualCapture+EnumProc]{param($h,$l) $id=0;[void][EFVisualCapture]::GetWindowThreadProcessId($h,[ref]$id);if($id -eq $pidToCapture -and [EFVisualCapture]::IsWindowVisible($h)){$script:windows.Add($h)};return $true}
 [void][EFVisualCapture]::EnumWindows($callback,[IntPtr]::Zero)
 $h=$process.MainWindowHandle
 if($Candidate){foreach($win in $script:windows){$name=New-Object System.Text.StringBuilder 128;[void][EFVisualCapture]::GetClassName($win,$name,128);if($name.ToString() -eq "WeaselPanel"){$h=$win;break}}}
 if($h -eq [IntPtr]::Zero){throw "No visible target window, process exit=$($process.HasExited)"}
 if($ResizeWidth -gt 0){[void][EFVisualCapture]::SetWindowPos($h,[IntPtr]::Zero,0,0,$ResizeWidth,$ResizeHeight,0x0002 -bor 0x0004 -bor 0x0010); Start-Sleep -Milliseconds 200}
 $r=New-Object EFVisualCapture+RECT;[void][EFVisualCapture]::GetWindowRect($h,[ref]$r)
 $bitmap=New-Object System.Drawing.Bitmap(($r.right-$r.left),($r.bottom-$r.top))
$graphics=[System.Drawing.Graphics]::FromImage($bitmap)
$dc=$graphics.GetHdc();$printed=[EFVisualCapture]::PrintWindow($h,$dc,2);$graphics.ReleaseHdc($dc)
 if(-not $printed){throw "Target window refused PrintWindow"}
 if(-not $Candidate){foreach($win in $script:windows){$name=New-Object System.Text.StringBuilder 128;[void][EFVisualCapture]::GetClassName($win,$name,128);if($name.ToString() -ne "WeaselPanel"){continue};$wr=New-Object EFVisualCapture+RECT;[void][EFVisualCapture]::GetWindowRect($win,[ref]$wr);$layer=New-Object System.Drawing.Bitmap(($wr.right-$wr.left),($wr.bottom-$wr.top));$lg=[System.Drawing.Graphics]::FromImage($layer);$ldc=$lg.GetHdc();[void][EFVisualCapture]::PrintWindow($win,$ldc,2);$lg.ReleaseHdc($ldc);$graphics.DrawImageUnscaled($layer,($wr.left-$r.left),($wr.top-$r.top));$lg.Dispose();$layer.Dispose()}}
 New-Item -ItemType Directory -Force (Split-Path $Target) | Out-Null
$bitmap.Save((Join-Path (Get-Location) $Target),[System.Drawing.Imaging.ImageFormat]::Png)
$graphics.Dispose();$bitmap.Dispose()
 Write-Output "$Target captured $($r.right-$r.left)x$($r.bottom-$r.top) HWND=$h"
} finally {if(-not $process.HasExited){$process.Kill()};$process.Dispose()}
