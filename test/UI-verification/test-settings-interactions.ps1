$ErrorActionPreference='Stop'
Add-Type @'
using System;using System.Text;using System.Runtime.InteropServices;using System.Collections.Generic;
public static class EFInteractions {
 public delegate bool EnumProc(IntPtr h,IntPtr l);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p,EnumProc cb,IntPtr l);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint id);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h,StringBuilder b,int n);
 [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
 [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h,int command);
 [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h,int id);
 [DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")] public static extern IntPtr SendMessageString(IntPtr h,uint m,IntPtr w,string value);
 [DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")] public static extern IntPtr SendMessageBuffer(IntPtr h,uint m,IntPtr w,System.Text.StringBuilder value);
 public static IntPtr Find(uint pid,string text,IntPtr parent) {
   IntPtr result=IntPtr.Zero;
   EnumProc cb=(h,l)=>{uint id;GetWindowThreadProcessId(h,out id);var b=new StringBuilder(512);GetWindowText(h,b,512);if(id==pid && b.ToString()==text && (parent==IntPtr.Zero || IsWindowVisible(h)) && !(text=="关闭" && h==GetDlgItem(parent,2))){result=h;return false;}return true;};
   if(parent==IntPtr.Zero)EnumWindows(cb,IntPtr.Zero);else EnumChildWindows(parent,cb,IntPtr.Zero);
   return result;
 }
}
'@
$root=(Get-Location).Path
$exe=Join-Path $root 'test/UI-verification/out/settings/settings_preview.exe'
$profile=Join-Path $root 'test/UI-verification/out/settings/profile'
$appearance=Join-Path $profile 'endfield.appearance.yaml'
function Open-TestWindow {
 $p=New-Object System.Diagnostics.Process
 $p.StartInfo.FileName=$exe
 $p.StartInfo.Arguments='"'+(Join-Path $root 'output/bundled-data')+'" "'+$profile+'" --show'
 $p.StartInfo.UseShellExecute=$false
 [void]$p.Start()
 Start-Sleep -Milliseconds 700
 $win=[EFInteractions]::Find($p.Id,'EndfieldIME | 设置',[IntPtr]::Zero)
 if($win -eq [IntPtr]::Zero){throw 'Settings window missing'}
 return @{Process=$p;Window=$win}
}
function Click-Label($state,$text){
 $control=[EFInteractions]::Find($state.Process.Id,$text,$state.Window)
 if($control -eq [IntPtr]::Zero){throw ('Missing button '+$text)}
 [void][EFInteractions]::SendMessage($control,0xF5,[IntPtr]::Zero,[IntPtr]::Zero)
 return $control
}
$env:ENDFIELD_SETTINGS_THEME='light';$env:ENDFIELD_SETTINGS_PAGE='appearance'
$state=Open-TestWindow
try {
 [void][EFInteractions]::ShowWindow($state.Window,6)
 if(-not [EFInteractions]::IsIconic($state.Window)){throw "Settings did not minimize for the activation test"}
 [void][EFInteractions]::PostMessage($state.Window,0x808f,[IntPtr]::Zero,[IntPtr]::Zero)
 Start-Sleep -Milliseconds 100
 if([EFInteractions]::IsIconic($state.Window) -or -not [EFInteractions]::IsWindowVisible($state.Window)){throw "Repeated settings request did not restore the window"}
 "PASS explicit settings request restores a minimized window"
 $off=Click-Label $state '关闭'
 $checked=[EFInteractions]::SendMessage($off,0xF0,[IntPtr]::Zero,[IntPtr]::Zero)
 if($checked.ToInt32() -ne 1){throw 'Off segment did not select'}
 [void](Click-Label $state '保存外观')
 Start-Sleep -Milliseconds 100
 $savedHash=(Get-FileHash $appearance).Hash
 [void][EFInteractions]::PostMessage($state.Window,0x10,[IntPtr]::Zero,[IntPtr]::Zero)
 if(-not $state.Process.WaitForExit(2000)){throw 'Saved window did not close directly'}
 'PASS save appearance and close without dirty prompt'
}finally{if(-not $state.Process.HasExited){$state.Process.Kill()};$state.Process.Dispose()}
$state=Open-TestWindow
try{
 [void](Click-Label $state '完整')
 [void][EFInteractions]::PostMessage($state.Window,0x10,[IntPtr]::Zero,[IntPtr]::Zero)
 Start-Sleep -Milliseconds 100
 $question=[EFInteractions]::Find($state.Process.Id,'放弃未保存的更改？',[IntPtr]::Zero)
 if($question -eq [IntPtr]::Zero){throw 'Dirty close did not ask for discard'}
 [void][EFInteractions]::PostMessage($question,0x111,[IntPtr]7,[IntPtr]::Zero)
 Start-Sleep -Milliseconds 100
 if($state.Process.HasExited){throw 'Keep-editing choice closed dialog'}
 if((Get-FileHash $appearance).Hash -ne $savedHash){throw 'Draft wrote appearance file'}
 [void][EFInteractions]::PostMessage($state.Window,0x10,[IntPtr]::Zero,[IntPtr]::Zero)
 Start-Sleep -Milliseconds 100
 $question=[EFInteractions]::Find($state.Process.Id,'放弃未保存的更改？',[IntPtr]::Zero)
 [void][EFInteractions]::PostMessage($question,0x111,[IntPtr]6,[IntPtr]::Zero)
 if(-not $state.Process.WaitForExit(2000)){throw 'Discard did not close window'}
 if((Get-FileHash $appearance).Hash -ne $savedHash){throw 'Discard changed saved appearance'}
 'PASS unsaved draft, keep-editing, discard, persisted hash'
}finally{if(-not $state.Process.HasExited){$state.Process.Kill()};$state.Process.Dispose()}
foreach($motion in @(@('关闭',0),@('轻量',1),@('完整',2))){
 $state=Open-TestWindow
 try{
  [void](Click-Label $state $motion[0])
  foreach($theme in @(@('浅色',1),@('深色',2))){
   [void](Click-Label $state $theme[0])
   [void](Click-Label $state '保存外观')
   $text=[IO.File]::ReadAllText($appearance)
   if($text -notmatch ('(?m)^motion: '+$motion[1]+'$')){throw 'Theme change lost saved motion preference'}
   if($text -notmatch ('(?m)^color_mode: '+$theme[1]+'$')){throw 'Theme preference failed to save'}
  }
  [void][EFInteractions]::PostMessage($state.Window,0x10,[IntPtr]::Zero,[IntPtr]::Zero)
  if(-not $state.Process.WaitForExit(2000)){throw 'Saved theme window did not close'}
  'PASS light/dark switch keeps motion level '+$motion[1]
 }finally{if(-not $state.Process.HasExited){$state.Process.Kill()};$state.Process.Dispose()}
}
$env:ENDFIELD_SETTINGS_PAGE='personalization'
$state=Open-TestWindow
try{
 [void](Click-Label $state '输入与候选')
 $spacing=[EFInteractions]::GetDlgItem($state.Window,3510)
 if($spacing -eq [IntPtr]::Zero){throw 'Candidate spacing control missing'}
 foreach($value in @(0,24,40,10)){
  [void][EFInteractions]::SendMessageString($spacing,0x000C,[IntPtr]::Zero,[string]$value)
  $buffer=New-Object System.Text.StringBuilder(32)
  [void][EFInteractions]::SendMessageBuffer($spacing,0x000D,[IntPtr]32,$buffer)
  if($buffer.ToString() -ne [string]$value){throw ('Candidate spacing text did not change to '+$value+', got '+$buffer.ToString())}
  [void](Click-Label $state '保存设置')
  $saved=[IO.File]::ReadAllText($appearance)
  if($saved -notmatch ('(?m)^candidate_spacing: '+$value+'$')){throw ('Candidate spacing did not persist value='+$value+' config='+$saved)}
 }
 [void][EFInteractions]::PostMessage($state.Window,0x10,[IntPtr]::Zero,[IntPtr]::Zero)
 if(-not $state.Process.WaitForExit(2000)){throw 'Saved spacing window did not close'}
 'PASS candidate spacing 0/24/40/10 persists from the settings page'
}finally{if(-not $state.Process.HasExited){$state.Process.Kill()};$state.Process.Dispose()}
