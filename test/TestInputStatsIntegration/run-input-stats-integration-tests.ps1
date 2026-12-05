# Builds and runs the isolated RimeWithWeaselHandler input-statistics
# integration harness. The harness compiles the current scoped
# RimeWithWeasel.cpp (rather than a possibly stale shared .lib), links the
# product x64 WeaselUI/WeaselIPC libraries and real rime.dll, and runs entirely
# below C:\b or the supplied -OutDir. It never reads the registry, never writes
# the real EndfieldIME profile and never starts the registered server.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File test\TestInputStatsIntegration\run-input-stats-integration-tests.ps1
#   pwsh -File test/TestInputStatsIntegration/run-input-stats-integration-tests.ps1 -OutDir C:\b\my-integration
param(
  [string]$OutDir = "",
  [string]$DataRoot = "",
  [string]$SharedData = ""
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path

if (-not $OutDir) {
  $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
  $OutDir = Join-Path "C:\b" "endfield-input-stats-integration\$stamp-$PID"
}
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
$objDir = Join-Path $OutDir "obj"
$binDir = Join-Path $OutDir "bin"
if (-not $DataRoot) { $DataRoot = Join-Path $OutDir "data" }
$DataRoot = [System.IO.Path]::GetFullPath($DataRoot)
if (-not $SharedData) { $SharedData = Join-Path $root "output\bundled-data" }
$SharedData = [System.IO.Path]::GetFullPath($SharedData)
New-Item -ItemType Directory -Force $objDir | Out-Null
New-Item -ItemType Directory -Force $binDir | Out-Null
New-Item -ItemType Directory -Force $DataRoot | Out-Null
New-Item -ItemType Directory -Force (Join-Path $OutDir "temp") | Out-Null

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

function Quote-Arg([string]$a) {
  if ($a -match '[\s"]') { return '"' + $a.Replace('"', '\"') + '"' }
  return $a
}

$vcvars = Find-VcVars
$boost = Find-BoostHeaders
$source = Join-Path $PSScriptRoot "TestInputStatsIntegration.cpp"
$handler = Join-Path $root "RimeWithWeasel\RimeWithWeasel.cpp"
$exe = Join-Path $binDir "TestInputStatsIntegration.exe"
$rimeDll = Join-Path $root "output\rime.dll"
if (-not (Test-Path $rimeDll)) { throw "rime.dll not found: $rimeDll" }
if (-not (Test-Path $SharedData)) { throw "bundled data directory not found: $SharedData" }

$common = @(
  "/nologo", "/std:c++17", "/EHsc", "/utf-8", "/MT", "/O2", "/DNDEBUG",
  "/DWIN32", "/DUNICODE", "/D_UNICODE",
  "/I$root\include", "/I$root\WeaselUI", "/I$boost"
)

$compileHandler = $common + @(
  "/Fo$objDir\RimeWithWeasel.obj", "/c", $handler
)
$compileTest = $common + @(
  "/Fo$objDir\TestInputStatsIntegration.obj", "/c", $source
)
$link = @(
  "/nologo", "/Fe$exe", "$objDir\TestInputStatsIntegration.obj",
  "$objDir\RimeWithWeasel.obj", "/link",
  "/LIBPATH:$root\msbuild\Release\x64", "/LIBPATH:$root\output",
  "/LIBPATH:$root\lib64", "/LIBPATH:$boost\stage\lib",
  "WeaselUI.lib", "WeaselIPC.lib", "rime.lib", "d2d1.lib", "dwrite.lib",
  "d3d11.lib", "dxgi.lib", "windowscodecs.lib", "shlwapi.lib", "shell32.lib",
  "user32.lib", "gdi32.lib", "ole32.lib", "oleaut32.lib", "uuid.lib",
  "advapi32.lib", "bcrypt.lib", "dcomp.lib", "shcore.lib"
)

function Command-Of([string[]]$arguments) {
  return "cl " + (($arguments | ForEach-Object { Quote-Arg $_ }) -join " ")
}

$cmdLine = 'call "' + $vcvars + '" >nul 2>&1 && ' +
  (Command-Of $compileHandler) + ' && ' +
  (Command-Of $compileTest) + ' && ' +
  (Command-Of $link)
Write-Host "workdir : $OutDir"
Write-Host "data    : $DataRoot"
Write-Host "shared  : $SharedData"
Write-Host "vcvars  : $vcvars"
Write-Host "command : $cmdLine"
cmd /c $cmdLine
if ($LASTEXITCODE -ne 0) { throw "compile/link failed with exit code $LASTEXITCODE" }
if (-not (Test-Path $exe)) { throw "expected $exe" }

Copy-Item -LiteralPath $rimeDll -Destination $binDir -Force
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
$oldPath = $env:PATH
try {
  $env:TEMP = Join-Path $OutDir "temp"
  $env:TMP = $env:TEMP
  $env:PATH = "$binDir;$root\output;$oldPath"
  Write-Host ""
  Write-Host "=== running $exe ==="
  & $exe $DataRoot $SharedData
  $testExit = $LASTEXITCODE
} finally {
  $env:TEMP = $oldTemp
  $env:TMP = $oldTmp
  $env:PATH = $oldPath
}
Write-Host ""
Write-Host "Test exit code: $testExit (artifacts: $OutDir)"
exit $testExit
