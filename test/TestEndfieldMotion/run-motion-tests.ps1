# Builds and runs the Endfield motion preference/IPC test in an isolated
# directory (never the repository msbuild/ or output trees) so several agents
# can compile at the same time. Works with Windows PowerShell 5.1 and pwsh 7.
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File test\TestEndfieldMotion\run-motion-tests.ps1
#   pwsh -File test/TestEndfieldMotion/run-motion-tests.ps1 -OutDir C:\b\my-motion
param(
  [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path

if (-not $OutDir) {
  $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
  $OutDir = Join-Path "C:\b" "endfield-motion\$stamp-$PID"
}
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
$objDir = Join-Path $OutDir "obj"
$binDir = Join-Path $OutDir "bin"
New-Item -ItemType Directory -Force $objDir | Out-Null
New-Item -ItemType Directory -Force $binDir | Out-Null

function Find-VcVars {
  if ($env:EF_VCVARS -and (Test-Path $env:EF_VCVARS)) { return $env:EF_VCVARS }
  $candidates = @(
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
  )
  foreach ($c in $candidates) { if (Test-Path $c) { return $c } }
  $vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
  if (Test-Path $vswhere) {
    $inst = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($inst) {
      $c = Join-Path $inst "VC\Auxiliary\Build\vcvars64.bat"
      if (Test-Path $c) { return $c }
    }
  }
  throw "vcvars64.bat not found; set EF_VCVARS to its path."
}

$vcvars = Find-VcVars

# Prefer the same Boost installation the solution builds against (weasel.props
# defaults BOOST_ROOT to C:\b); fall back to the vendored headers only when no
# built libraries are available there.
function Find-BoostRoot {
  $candidates = @()
  if ($env:BOOST_ROOT) { $candidates += $env:BOOST_ROOT }
  $candidates += @("C:\b", (Join-Path $root "deps\boost_1_84_0"))
  foreach ($c in $candidates) {
    if ((Test-Path (Join-Path $c "boost\archive\text_woarchive.hpp")) -and
        (Test-Path (Join-Path $c "stage\lib"))) { return $c }
  }
  foreach ($c in $candidates) {
    if (Test-Path (Join-Path $c "boost\archive\text_woarchive.hpp")) { return $c }
  }
  throw "Boost not found; set BOOST_ROOT to a Boost tree with headers and stage\lib."
}
$boost = Find-BoostRoot
$boostLib = Join-Path $boost "stage\lib"
$boostHasLibs = Test-Path $boostLib
if (-not $boostHasLibs) {
  throw "Boost libraries missing at $boostLib (Boost.Serialization is required)."
}

# Only the IPC sources needed by ResponseParser are compiled here. Linking a
# prebuilt WeaselIPC.lib would mix the new UIStyle layout with stale objects.
$sources = @(
  (Join-Path $PSScriptRoot "TestEndfieldMotion.cpp"),
  (Join-Path $root "WeaselIPC\ResponseParser.cpp"),
  (Join-Path $root "WeaselIPC\Deserializer.cpp"),
  (Join-Path $root "WeaselIPC\ActionLoader.cpp"),
  (Join-Path $root "WeaselIPC\Committer.cpp"),
  (Join-Path $root "WeaselIPC\ContextUpdater.cpp"),
  (Join-Path $root "WeaselIPC\Configurator.cpp"),
  (Join-Path $root "WeaselIPC\Styler.cpp")
)

$clArgs = @(
  "/nologo", "/std:c++17", "/EHsc", "/utf-8", "/MT", "/O2", "/DNDEBUG",
  "/DWIN32", "/DUNICODE", "/D_UNICODE",
  "/I$root\include", "/I$boost", "/I$root\WeaselIPC",
  "/Fo$objDir\", "/Fe$binDir\TestEndfieldMotion.exe"
) + $sources
$clArgs += @("/link", "/SUBSYSTEM:CONSOLE", "/LIBPATH:$boostLib",
  "user32.lib", "gdi32.lib", "advapi32.lib", "ole32.lib", "shlwapi.lib")

function Quote-Arg([string]$a) {
  if ($a -match '[\s"]') { return '"' + $a.Replace('"', '\"') + '"' }
  return $a
}

$cmdLine = 'call "' + $vcvars + '" >nul 2>&1 && cl ' + (($clArgs | ForEach-Object { Quote-Arg $_ }) -join " ")
Write-Host "workdir : $OutDir"
Write-Host "vcvars  : $vcvars"
Write-Host "command : $cmdLine"
cmd /c $cmdLine
if ($LASTEXITCODE -ne 0) { throw "compile failed with exit code $LASTEXITCODE" }

$exe = Join-Path $binDir "TestEndfieldMotion.exe"
if (-not (Test-Path $exe)) { throw "expected $exe" }
Write-Host ""
Write-Host "=== running $exe ==="
& $exe
$testExit = $LASTEXITCODE
Write-Host ""
Write-Host "Test exit code: $testExit (artifacts: $OutDir)"
exit $testExit
