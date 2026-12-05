# Builds and runs the native candidate-flow harness against the product
# WeaselUI sources in an isolated scratch directory (no msbuild/shared output).
# Usage:
#   pwsh -File test/TestEndfieldMotion/run-candidate-flow-tests.ps1
#   pwsh -File test/TestEndfieldMotion/run-candidate-flow-tests.ps1 -OutDir C:\b\my-flow
param(
  [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path

if (-not $OutDir) {
  $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
  $OutDir = Join-Path "C:\b" "endfield-candidate-flow\$stamp-$PID"
}
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
$objDir = Join-Path $OutDir "obj"
$binDir = Join-Path $OutDir "bin"
$captureDir = Join-Path $OutDir "captures"
New-Item -ItemType Directory -Force $objDir | Out-Null
New-Item -ItemType Directory -Force $binDir | Out-Null
New-Item -ItemType Directory -Force $captureDir | Out-Null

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

function Find-BoostHeaders {
  $candidates = @()
  if ($env:BOOST_ROOT) { $candidates += $env:BOOST_ROOT }
  $candidates += @("C:\b", (Join-Path $root "deps\boost_1_84_0"))
  foreach ($c in $candidates) {
    if (Test-Path (Join-Path $c "boost\serialization\vector.hpp")) { return $c }
  }
  throw "Boost headers not found; set BOOST_ROOT."
}

$vcvars = Find-VcVars
$boost = Find-BoostHeaders

# Compile the real product UI sources here (not a prebuilt library) so the
# harness always tests this working tree.
$sources = @(
  (Join-Path $PSScriptRoot "TestCandidateFlow.cpp"),
  (Join-Path $root "WeaselUI\WeaselUI.cpp"),
  (Join-Path $root "WeaselUI\WeaselPanel.cpp"),
  (Join-Path $root "WeaselUI\d2d.cpp"),
  (Join-Path $root "WeaselUI\Layout.cpp"),
  (Join-Path $root "WeaselUI\StandardLayout.cpp"),
  (Join-Path $root "WeaselUI\VerticalLayout.cpp"),
  (Join-Path $root "WeaselUI\HorizontalLayout.cpp"),
  (Join-Path $root "WeaselUI\VHorizontalLayout.cpp"),
  (Join-Path $root "WeaselUI\FullScreenLayout.cpp")
)

$clArgs = @(
  "/nologo", "/std:c++17", "/EHsc", "/utf-8", "/MT", "/O2", "/DNDEBUG",
  "/DWIN32", "/DUNICODE", "/D_UNICODE", "/D_CRT_SECURE_NO_WARNINGS",
  "/I$root\include", "/I$root\WeaselUI", "/I$boost",
  "/Fo$objDir\", "/Fe$binDir\TestCandidateFlow.exe"
) + $sources
$clArgs += @("/link", "/SUBSYSTEM:CONSOLE",
  "d2d1.lib", "dwrite.lib", "d3d11.lib", "dxgi.lib", "dxguid.lib",
  "windowscodecs.lib", "dcomp.lib", "shcore.lib", "dwmapi.lib",
  "gdiplus.lib", "comctl32.lib", "user32.lib", "gdi32.lib", "ole32.lib",
  "oleaut32.lib", "uuid.lib", "bcrypt.lib", "advapi32.lib", "shlwapi.lib",
  "shell32.lib")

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

$exe = Join-Path $binDir "TestCandidateFlow.exe"
if (-not (Test-Path $exe)) { throw "expected $exe" }
Write-Host ""
Write-Host "=== running $exe ==="
& $exe "--out=$captureDir"
$testExit = $LASTEXITCODE
Write-Host ""
Write-Host "Test exit code: $testExit (artifacts: $OutDir)"
exit $testExit
