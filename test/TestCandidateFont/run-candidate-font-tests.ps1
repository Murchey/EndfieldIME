# Builds and runs the isolated user-imported candidate-font test. Everything is
# written under C:\b or the supplied -OutDir, never into the repository's
# msbuild/output trees. The test itself redirects WeaselUserDataPath() to a
# temporary directory, so it never sees the real EndfieldIME profile.
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File test\TestCandidateFont\run-candidate-font-tests.ps1
#   pwsh -File test/TestCandidateFont/run-candidate-font-tests.ps1 -OutDir C:\b\my-font
param(
  [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path

if (-not $OutDir) {
  $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
  $OutDir = Join-Path "C:\b" "endfield-candidate-font\$stamp-$PID"
}
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
$objDir = Join-Path $OutDir "obj"
$binDir = Join-Path $OutDir "bin"
New-Item -ItemType Directory -Force $objDir | Out-Null
New-Item -ItemType Directory -Force $binDir | Out-Null

# Guard the feature contract: imported fonts live only in the user-data store.
$registration = Select-String -Path @((Join-Path $root "WeaselUI\d2d.cpp"), (Join-Path $root "include\EndfieldCandidateFont.h")) -Pattern 'AddFontResource|RemoveFontResource|AddFontMemResource' -ErrorAction SilentlyContinue
if ($registration) {
  throw "candidate fonts must not use system font registration: $($registration -join '; ')"
}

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

function Find-BoostRoot {
  $candidates = @()
  if ($env:BOOST_ROOT) { $candidates += $env:BOOST_ROOT }
  $candidates += @("C:\b", (Join-Path $root "deps\boost_1_84_0"))
  foreach ($c in $candidates) {
    if (Test-Path (Join-Path $c "boost\archive\text_woarchive.hpp")) { return $c }
  }
  throw "Boost headers not found; set BOOST_ROOT to a Boost tree."
}

$vcvars = Find-VcVars
$boost = Find-BoostRoot

$sources = @(
  (Join-Path $PSScriptRoot "TestCandidateFont.cpp"),
  (Join-Path $root "WeaselUI\d2d.cpp")
)

$clArgs = @(
  "/nologo", "/std:c++17", "/EHsc", "/utf-8", "/MT", "/O2", "/DNDEBUG",
  "/DWIN32", "/DUNICODE", "/D_UNICODE",
  "/I$root\include", "/I$root\WeaselUI", "/I$boost",
  "/Fo$objDir\", "/Fe$binDir\TestCandidateFont.exe"
) + $sources
$clArgs += @("/link", "/SUBSYSTEM:CONSOLE",
  "user32.lib", "gdi32.lib", "advapi32.lib", "ole32.lib", "shell32.lib",
  "shlwapi.lib", "dwmapi.lib", "shcore.lib", "d2d1.lib", "dwrite.lib",
  "dxgi.lib", "d3d11.lib", "dcomp.lib", "windowscodecs.lib")

function Quote-Arg([string]$a) {
  if ($a -match '[\s"]') { return '"' + $a.Replace('"', '\"') + '"' }
  return $a
}

$cmdLine = 'call "' + $vcvars + '" >nul 2>&1 && cl ' + (($clArgs | ForEach-Object { Quote-Arg $_ }) -join " ")
Write-Host "workdir : $OutDir"
Write-Host "vcvars  : $vcvars"
Write-Host "boost   : $boost"
Write-Host "command : $cmdLine"
cmd /c $cmdLine
if ($LASTEXITCODE -ne 0) { throw "compile failed with exit code $LASTEXITCODE" }

$exe = Join-Path $binDir "TestCandidateFont.exe"
if (-not (Test-Path $exe)) { throw "expected $exe" }
Write-Host ""
Write-Host "=== running $exe ==="
& $exe
$testExit = $LASTEXITCODE
Write-Host ""
Write-Host "Test exit code: $testExit (artifacts: $OutDir)"
exit $testExit
