# Builds and runs the isolated aggregate input-statistics test.
# Everything is written under C:\b or the supplied -OutDir; the test itself
# stores its aggregate files under -DataRoot, never in the real EndfieldIME
# profile and never in msbuild/output trees. No registry key is touched.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File test\TestEndfieldInputStats\run-input-stats-tests.ps1
#   pwsh -File test/TestEndfieldInputStats/run-input-stats-tests.ps1 -OutDir C:\b\my-stats
param(
  [string]$OutDir = "",
  [string]$DataRoot = ""
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path

if (-not $OutDir) {
  $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
  $OutDir = Join-Path "C:\b" "endfield-input-stats\$stamp-$PID"
}
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
$objDir = Join-Path $OutDir "obj"
$binDir = Join-Path $OutDir "bin"
if (-not $DataRoot) { $DataRoot = Join-Path $OutDir "data" }
$DataRoot = [System.IO.Path]::GetFullPath($DataRoot)
New-Item -ItemType Directory -Force $objDir | Out-Null
New-Item -ItemType Directory -Force $binDir | Out-Null
New-Item -ItemType Directory -Force $DataRoot | Out-Null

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
$source = Join-Path $PSScriptRoot "TestEndfieldInputStats.cpp"

$clArgs = @(
  "/nologo", "/std:c++17", "/EHsc", "/utf-8", "/MT", "/O2", "/DNDEBUG",
  "/W4", "/DWIN32", "/DUNICODE", "/D_UNICODE",
  "/I$root\include",
  "/Fo$objDir\", "/Fe$binDir\TestEndfieldInputStats.exe",
  $source
)
$clArgs += @("/link", "/SUBSYSTEM:CONSOLE")

function Quote-Arg([string]$a) {
  if ($a -match '[\s"]') { return '"' + $a.Replace('"', '\"') + '"' }
  return $a
}

$cmdLine = 'call "' + $vcvars + '" >nul 2>&1 && cl ' + (($clArgs | ForEach-Object { Quote-Arg $_ }) -join " ")
Write-Host "workdir : $OutDir"
Write-Host "data    : $DataRoot"
Write-Host "vcvars  : $vcvars"
Write-Host "command : $cmdLine"
cmd /c $cmdLine
if ($LASTEXITCODE -ne 0) { throw "compile failed with exit code $LASTEXITCODE" }

$exe = Join-Path $binDir "TestEndfieldInputStats.exe"
if (-not (Test-Path $exe)) { throw "expected $exe" }
Write-Host ""
Write-Host "=== running $exe ==="
& $exe $DataRoot
$testExit = $LASTEXITCODE
Write-Host ""
Write-Host "Test exit code: $testExit (artifacts: $OutDir)"
exit $testExit
