[CmdletBinding()]
param(
  [ValidateSet('msbuild', 'xmake')][string]$Builder = 'msbuild',
  [string]$Tag,
  [string]$RimeTag = '1.18.0',
  [switch]$Prepared,
  [switch]$Help
)

$ErrorActionPreference = 'Stop'
if ($Help) {
  @'
Usage: build_release.bat [-Builder msbuild|xmake] [-Tag vX.Y.Z[-suffix]]
                         [-RimeTag TAG] [-Prepared] [-Help]
Requires VS 2022 x86/x64/ARM/ARM64/ARM64EC tools, Git Bash, NuGet and NSIS.
The batch wrapper automatically loads the VS environment. Set BOOST_ROOT to
use an existing Boost source tree. Otherwise, the
script prepares Boost 1.84.0, Rime dependencies and bundled schema data.
-Prepared reuses CI's Boost, Rime and data setup without downloading them.
Artifacts: dist/<version>/
This script never creates a tag, pushes, uploads or publishes anything.
'@
  return
}

. (Join-Path $PSScriptRoot 'Release-Version.ps1')
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$sevenZip = Join-Path $repo 'output/7z.exe'

function Invoke-Checked {
  param([string]$File, [string[]]$Arguments)
  & $File @Arguments
  if ($LASTEXITCODE -ne 0) { throw "$File exited with code $LASTEXITCODE." }
}

function Require-File([string]$Path) {
  $file = Get-Item -LiteralPath $Path -ErrorAction SilentlyContinue
  if (-not $file -or $file.PSIsContainer -or $file.Length -eq 0) {
    throw "Missing or empty build input: $Path"
  }
}

Push-Location -LiteralPath $repo
try {
  $release = Get-ReleaseVersion -Tag $Tag
  if (-not $Tag) {
    $shortSha = & git rev-parse --short HEAD
    if ($LASTEXITCODE -ne 0 -or $shortSha -notmatch '\A[0-9a-f]+\z') {
      throw 'Could not determine the current Git commit.'
    }
    $release.ArtifactVersion += "-$shortSha"
    if ($env:GITHUB_EVENT_NAME -eq 'pull_request' -or $env:GITHUB_ACTIONS -eq 'true') {
      $release.ArtifactVersion += "-ci.$($env:GITHUB_RUN_ID).$($env:GITHUB_RUN_ATTEMPT)"
    }
  }
  $versionParts = $release.Version.Split('.')
  $env:VERSION_MAJOR = $versionParts[0]
  $env:VERSION_MINOR = $versionParts[1]
  $env:VERSION_PATCH = $versionParts[2]
  $env:WEASEL_VERSION = $release.Version
  $env:WEASEL_BUILD = $release.Build
  $env:FILE_VERSION = "$($release.Version).$($release.Build)"
  $env:PRODUCT_VERSION = "$($release.Version).$($release.Build)"
  $env:RELEASE_BUILD = '1'
  $env:WEASEL_RELEASE_DRIVER = '1'
  $env:WEASEL_ROOT = $repo
  $env:BJAM_TOOLSET = 'msvc-14.3'
  $env:PLATFORM_TOOLSET = 'v143'

  if (-not $env:BOOST_ROOT) { $env:BOOST_ROOT = Join-Path $repo 'deps/boost_1_84_0' }
  $env:BOOST_ROOT = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($env:BOOST_ROOT)
  # Prefer Git for Windows Bash over the identically named WSL launcher.
  $git = Get-Command git.exe -ErrorAction SilentlyContinue
  if ($git) {
    $gitBash = Join-Path (Split-Path (Split-Path $git.Source)) 'bin'
    if (Test-Path -LiteralPath (Join-Path $gitBash 'bash.exe')) { $env:Path = "$gitBash;$env:Path" }
  }
  foreach ($tool in @('git.exe', 'msbuild.exe', 'cscript.exe', 'bash.exe', 'cl.exe')) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
      throw "$tool was not found. Use a VS 2022 developer shell and install Git for Windows."
    }
  }
  $missing = @()
  if ($Builder -eq 'xmake' -and -not (Get-Command xmake.exe -ErrorAction SilentlyContinue)) {
    $missing += 'xmake.exe (required for -Builder xmake)'
  }
  $nsis = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'NSIS/Bin/makensis.exe'
  if (-not (Test-Path -LiteralPath $nsis -PathType Leaf)) {
    $missing += 'NSIS at %ProgramFiles(x86)%/NSIS/Bin/makensis.exe'
  }
  if (-not $Prepared -and -not (Get-Command nuget.exe -ErrorAction SilentlyContinue)) {
    $missing += 'NuGet CLI (nuget.exe)'
  }
  if (-not $env:VCToolsInstallDir) {
    $missing += 'Visual Studio C++ toolchain environment (VCToolsInstallDir)'
  } else {
    foreach ($arch in @('arm', 'arm64')) {
      $compiler = Join-Path $env:VCToolsInstallDir "bin/Hostx64/$arch/cl.exe"
      $atl = Join-Path $env:VCToolsInstallDir "atlmfc/lib/$arch/atls.lib"
      if (-not (Test-Path -LiteralPath $compiler -PathType Leaf)) {
        $missing += "Visual Studio C++ $arch compiler"
      }
      if (-not (Test-Path -LiteralPath $atl -PathType Leaf)) {
        $missing += "Visual Studio C++ $arch ATL libraries"
      }
    }
  }
  $vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio/Installer/vswhere.exe'
  if (Test-Path -LiteralPath $vswhere -PathType Leaf) {
    $arm64EcInstall = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64EC -property installationPath
    if ($LASTEXITCODE -ne 0 -or -not $arm64EcInstall) {
      $missing += 'Visual Studio C++ ARM64EC component (Microsoft.VisualStudio.Component.VC.Tools.ARM64EC)'
    }
  } else {
    $missing += 'Visual Studio Installer vswhere.exe (required to detect ARM64EC tools)'
  }
  if ($missing.Count) {
    throw ('Missing build prerequisites: ' + ($missing -join '; ') +
      '. Install the missing VS 2022 ARM/ARM64/ARM64EC C++ and ATL components and tools, then retry.')
  }
  Require-File $sevenZip

  if (-not $Prepared) {
    & (Join-Path $PSScriptRoot 'Prepare-WinSparkle.ps1')
    if (-not (Test-Path -LiteralPath 'plum/rime-install' -PathType Leaf)) {
      Invoke-Checked 'git.exe' @('submodule', 'update', '--init', '--', 'plum')
    }
    if (-not (Test-Path -LiteralPath (Join-Path $env:BOOST_ROOT 'boost/version.hpp') -PathType Leaf)) {
      if ($env:BOOST_ROOT -ne (Join-Path $repo 'deps/boost_1_84_0')) { throw "No Boost source at $env:BOOST_ROOT." }
      if (-not (Test-Path -LiteralPath 'deps/boost_1_84_0.7z' -PathType Leaf)) {
        New-Item -ItemType Directory -Force -Path 'deps' | Out-Null
        if ($PSVersionTable.PSEdition -eq 'Desktop') { [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12 }
        Invoke-WebRequest -UseBasicParsing -Uri 'https://archives.boost.io/release/1.84.0/source/boost_1_84_0.7z' -OutFile 'deps/boost_1_84_0.7z'
      }
      Invoke-Checked $sevenZip @('x', '-y', '-odeps', 'deps/boost_1_84_0.7z')
    }
    Invoke-Checked './build.bat' @('release', 'boost', 'arm64')
    # get-rime checks for 7z in PATH and copies the required x86/x64 libraries.
    $env:Path = "$(Join-Path $repo 'output');$env:Path"
    $rimeArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $repo 'get-rime.ps1'), '-use', 'dev')
    if ($RimeTag) { $rimeArgs += @('-tag', $RimeTag) }
    Invoke-Checked 'powershell.exe' $rimeArgs
    Invoke-Checked './build.bat' @('release', 'data')
  }

  foreach ($path in @('include/rime_api.h', 'lib/rime.lib', 'lib64/rime.lib',
      'lib/WinSparkle.lib', 'lib64/WinSparkle.lib', 'output/rime.dll',
      'output/Win32/rime.dll', 'output/WinSparkle.dll', 'output/Win32/WinSparkle.dll', 'output/WinSparkle-COPYING.txt',
      'output/data/essay.txt', 'output/rime-install.bat')) { Require-File $path }
  Require-File (Join-Path $env:BOOST_ROOT 'boost/version.hpp')
  if (-not (Get-ChildItem 'output/data/opencc' -Filter 'TSCharacters.ocd*' -File -ErrorAction SilentlyContinue)) {
    throw 'Missing OpenCC data from the Rime build.'
  }

  $source = Join-Path $repo "output/archives/EndfieldIME-$($env:PRODUCT_VERSION)-installer.exe"
  # Ensure the exact output expected from this invocation cannot be stale.
  if (Test-Path -LiteralPath $source) { Remove-Item -LiteralPath $source -Force }
  $worker = if ($Builder -eq 'xmake') { './xbuild.bat' } else { './build.bat' }
  Write-Host "Building EndfieldIME $($release.ArtifactVersion) with $Builder (x86/x64/ARM/ARM64/ARM64X)."
  Invoke-Checked $worker @('release', 'rebuild', 'arm64', 'weasel', 'installer')
  Require-File $source

  # Inspect the actual installer, not just the output folder. Never run it here.
  $listing = & $sevenZip l -slt $source
  if ($LASTEXITCODE -ne 0) { throw '7-Zip could not list the freshly built NSIS installer.' }
  . (Join-Path $PSScriptRoot 'Release-Payload.ps1')
  Assert-InstallerListing $listing

  $destination = Join-Path $repo "dist/$($release.ArtifactVersion)"
  $nameSuffix = if ($Builder -eq "msbuild") { "" } else { "-xmake" }
  $pdbs = @(Get-ChildItem 'output' -Filter '*.pdb' -Recurse -File | ForEach-Object {
    $_.FullName.Substring((Join-Path $repo 'output').Length + 1)
  })
  if ($pdbs.Count -eq 0) { throw 'No PDBs were produced by the Release build.' }
  $temporaryRoot = Join-Path $repo 'dist'
  New-Item -ItemType Directory -Force -Path $temporaryRoot | Out-Null
  $staging = Join-Path $temporaryRoot ('.staging-' + [guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory -Path $staging | Out-Null
  try {
    $installerName = "EndfieldIME-$($release.ArtifactVersion)$nameSuffix-windows-installer.exe"
    $symbolsName = "EndfieldIME-$($release.ArtifactVersion)$nameSuffix-symbols.7z"
    $checksumName = if ($Builder -eq "msbuild") { "SHA256SUMS.txt" } else { "SHA256SUMS-xmake.txt" }
    $stagedInstaller = Join-Path $staging $installerName
    $stagedSymbols = Join-Path $staging $symbolsName
    Copy-Item -LiteralPath $source -Destination $stagedInstaller
    Push-Location (Join-Path $repo 'output')
    try { Invoke-Checked $sevenZip (@('a', '-t7z', $stagedSymbols) + $pdbs) } finally { Pop-Location }
    $checksums = foreach ($file in @(Get-Item -LiteralPath $stagedInstaller, $stagedSymbols)) {
      '{0}  {1}' -f (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant(), $file.Name
    }
    [IO.File]::WriteAllText((Join-Path $staging $checksumName), (($checksums -join "`n") + "`n"), [Text.Encoding]::ASCII)
    New-Item -ItemType Directory -Force -Path $destination | Out-Null
    foreach ($name in @($installerName, $symbolsName, $checksumName)) {
      Move-Item -LiteralPath (Join-Path $staging $name) -Destination (Join-Path $destination $name) -Force
    }
  } finally {
    if (Test-Path -LiteralPath $staging -PathType Container) { Remove-Item -LiteralPath $staging -Recurse -Force }
  }
  $installer = Join-Path $destination $installerName
  Write-Host "Release outputs: $destination"
  Write-Host "Release outputs: $destination"
  if ($env:GITHUB_OUTPUT) {
    Add-Content -LiteralPath $env:GITHUB_OUTPUT -Encoding utf8 -Value @(
      "artifact_path=$destination", "installer_path=$installer", "artifact_version=$($release.ArtifactVersion)"
    )
  }
} finally {
  Pop-Location
}