param([string]$OutputDirectory = (Join-Path $PSScriptRoot '../output'))
$ErrorActionPreference = 'Stop'
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class InputStatusResources {
 [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr LoadLibraryEx(string path, IntPtr file, uint flags);
 [DllImport("kernel32.dll")] public static extern bool FreeLibrary(IntPtr module);
 [DllImport("user32.dll", SetLastError=true)] public static extern IntPtr LoadMenuW(IntPtr module, IntPtr id);
 [DllImport("user32.dll")] public static extern IntPtr GetSubMenu(IntPtr menu, int index);
 [DllImport("user32.dll")] public static extern int GetMenuItemCount(IntPtr menu);
 [DllImport("user32.dll")] public static extern uint GetMenuItemID(IntPtr menu, int position);
 [DllImport("user32.dll")] public static extern bool DestroyMenu(IntPtr menu);
 [DllImport("user32.dll", SetLastError=true)] public static extern IntPtr LoadImageW(IntPtr module, IntPtr name, uint type, int width, int height, uint flags);
 [DllImport("user32.dll")] public static extern bool DestroyIcon(IntPtr icon);
}
'@
foreach ($name in @('endfieldime.dll','endfieldimex64.dll','endfieldimeARM.dll','endfieldimeARM64.dll','WeaselServer.exe')) {
 $path = (Resolve-Path (Join-Path $OutputDirectory $name)).Path
 $module = [InputStatusResources]::LoadLibraryEx($path,[IntPtr]::Zero,2)
 if ($module -eq [IntPtr]::Zero) { throw "Cannot read resources in $name" }
 try {
  foreach ($iconId in @(101,102,103)) {
   $icon = [InputStatusResources]::LoadImageW($module,[IntPtr]$iconId,1,16,16,0)
   if ($icon -eq [IntPtr]::Zero) { throw "Missing state icon $iconId in $name" }
   [void][InputStatusResources]::DestroyIcon($icon)
  }
  if ($name -ne 'WeaselServer.exe') {
   foreach ($menuId in @(105,108,109)) {
    $menu = [InputStatusResources]::LoadMenuW($module,[IntPtr]$menuId)
    if ($menu -eq [IntPtr]::Zero) { throw "Missing state menu $menuId in $name" }
    try {
     $popup = [InputStatusResources]::GetSubMenu($menu,0)
     $found = $false
     for ($index=0; $index -lt [InputStatusResources]::GetMenuItemCount($popup); $index++) {
      if ([InputStatusResources]::GetMenuItemID($popup,$index) -eq 40017) { $found=$true }
     }
     if (-not $found) { throw "Missing input statistics in state menu $menuId in $name" }
    } finally { [void][InputStatusResources]::DestroyMenu($menu) }
   }
  }
  Write-Output "PASS status icons and statistics menus in $name"
 } finally { [void][InputStatusResources]::FreeLibrary($module) }
}
