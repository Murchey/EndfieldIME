[CmdletBinding()]
param(
  [ValidateSet('msbuild', 'xmake')][string]$Builder = 'msbuild',
  [string]$Tag,
  [string]$RimeTag = '1.18.0',
  [switch]$Prepared,
  [switch]$PrebuiltWinSparkle,
  [switch]$Source,
  [switch]$Help,
  [string]$GitHubProxy = $env:ENDFIELD_GITHUB_PROXY,
  [string]$BoostUrl = $env:ENDFIELD_BOOST_URL
)

$ErrorActionPreference = 'Stop'
if ($Help) {
  @'
Usage: build_release.bat [-Builder msbuild|xmake] [-Tag vX.Y.Z[-suffix]]
                         [-RimeTag TAG] [-Prepared] [-GitHubProxy URL]
                         [-BoostUrl URL] [-PrebuiltWinSparkle|-Source] [-Help]
Requires VS 2022 x86/x64/ARM/ARM64/ARM64EC tools, Git Bash, NuGet and NSIS.
The batch wrapper automatically loads the VS environment. Set BOOST_ROOT to
use an existing Boost source tree. Otherwise, the
script prepares Boost 1.84.0, Rime dependencies and bundled schema data.
Local builds reuse complete existing Boost/Rime/schema inputs automatically;
-Prepared forces reuse or fails fast if a required input is missing. -Source
explicitly rebuilds WinSparkle from the pinned source. CI uses -Source.
-PrebuiltWinSparkle selects the bundled older WinSparkle binaries explicitly.
-GitHubProxy URL routes GitHub downloads through a compatible proxy.
-Source forces WinSparkle source build; when omitted, WinSparkle is source-built
unless -PrebuiltWinSparkle is explicitly requested.
The WinSparkle source, submodules and NuGet packages are cached under deps.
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
  if ($GitHubProxy) {
    $proxyBase = $GitHubProxy.TrimEnd('/')
    if ($proxyBase -notmatch '^https?://[^/]+$') { throw "Invalid GitHub proxy URL: $GitHubProxy" }
    $env:ENDFIELD_GITHUB_PROXY = $proxyBase
    $env:GIT_CONFIG_COUNT = '1'
    $env:GIT_CONFIG_KEY_0 = "url.$proxyBase/https://github.com/.insteadOf"
    $env:GIT_CONFIG_VALUE_0 = 'https://github.com/'
    Write-Host "Downloading GitHub content via $proxyBase"
  }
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
  $arm64EcCompiler = if ($env:VCToolsInstallDir) { Join-Path $env:VCToolsInstallDir 'bin/Hostx64/arm64ec/cl.exe' } else { $null }
  if (-not ($arm64EcCompiler -and (Test-Path -LiteralPath $arm64EcCompiler -PathType Leaf))) {
    $vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio/Installer/vswhere.exe'
    $arm64EcInstall = $null
    if (Test-Path -LiteralPath $vswhere -PathType Leaf) {
      $arm64EcInstall = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64EC -property installationPath
    }
    if ($LASTEXITCODE -ne 0 -or -not $arm64EcInstall) {
      $missing += 'Visual Studio C++ ARM64EC tools (Microsoft.VisualStudio.Component.VC.Tools.ARM64EC)'
    }
  }
  if ($missing.Count) {
    throw ('Missing build prerequisites: ' + ($missing -join '; ') +
      '. Install the missing VS 2022 ARM/ARM64/ARM64EC C++ and ATL components and tools, then retry.')
  }
  Require-File $sevenZip

  if ($PrebuiltWinSparkle -and $Source) { throw 'Choose either -PrebuiltWinSparkle or -Source.' }
  $preparedInputs = @(
    'include/rime_api.h', 'lib/rime.lib', 'lib64/rime.lib',
    'lib/WinSparkle.lib', 'lib64/WinSparkle.lib',
    'output/rime.dll', 'output/Win32/rime.dll',
    'output/WinSparkle.dll', 'output/Win32/WinSparkle.dll',
    'output/WinSparkle-COPYING.txt', 'output/rime-install.bat',
    'plum/rime-install', 'output/bundled-data/default.yaml'
  )
  $reuseLocalInputs = -not $Source -and -not $PrebuiltWinSparkle -and
    (Test-Path -LiteralPath (Join-Path $env:BOOST_ROOT 'boost/version.hpp') -PathType Leaf) -and
    -not ($preparedInputs | Where-Object { -not (Test-Path -LiteralPath $_ -PathType Leaf) }) -and
    [bool](Get-ChildItem 'output/data/opencc' -Filter 'TSCharacters.ocd*' -File -ErrorAction SilentlyContinue)
  if ($reuseLocalInputs) {
    $Prepared = $true
    Write-Host 'Reusing complete local Boost, Rime, WinSparkle and schema inputs; skipping dependency downloads and rebuilds.'
  }
  # A complete local build can reuse its existing inputs. Otherwise prepare
  # the pinned source dependency unless prebuilt mode was explicitly requested.
  $usePrebuiltWinSparkle = $PrebuiltWinSparkle -or (-not $Source -and $reuseLocalInputs)
  $env:ENDFIELD_WINSPARKLE_PREBUILT = if ($usePrebuiltWinSparkle) { '1' } else { '0' }
  if (-not $Prepared) {
    if (-not $PrebuiltWinSparkle -and -not (Get-Command nuget.exe -ErrorAction SilentlyContinue)) {
      throw 'NuGet CLI (nuget.exe) is required to prepare WinSparkle from source.'
    }
    & (Join-Path $PSScriptRoot 'Prepare-WinSparkle.ps1')
    if (-not (Test-Path -LiteralPath 'plum/rime-install' -PathType Leaf)) {
      Invoke-Checked 'git.exe' @('submodule', 'update', '--init', '--', 'plum')
    }
    if (-not (Test-Path -LiteralPath (Join-Path $env:BOOST_ROOT 'boost/version.hpp') -PathType Leaf)) {
      if ($env:BOOST_ROOT -ne (Join-Path $repo 'deps/boost_1_84_0')) { throw "No Boost source at $env:BOOST_ROOT." }
      if (Test-Path -LiteralPath 'deps/boost_1_84_0.7z' -PathType Leaf) {
        # Drop an interrupted download instead of extracting a truncated archive.
        if ((Get-Item 'deps/boost_1_84_0.7z').Length -lt 50MB) { Remove-Item -LiteralPath 'deps/boost_1_84_0.7z' -Force }
      }
      if (-not (Test-Path -LiteralPath 'deps/boost_1_84_0.7z' -PathType Leaf)) {
        New-Item -ItemType Directory -Force -Path 'deps' | Out-Null
        if ($PSVersionTable.PSEdition -eq 'Desktop') { [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12 }
        $boostSource = if ($BoostUrl) { $BoostUrl } else { 'https://archives.boost.io/release/1.84.0/source/boost_1_84_0.7z' }
        Write-Host "Downloading Boost from $boostSource"
        Invoke-WebRequest -UseBasicParsing -Uri $boostSource -OutFile 'deps/boost_1_84_0.7z'
      }
      if (-not (Test-Path -LiteralPath 'deps/boost_1_84_0' -PathType Container)) {
        Invoke-Checked $sevenZip @('x', '-y', '-odeps', 'deps/boost_1_84_0.7z')
        if ((Test-Path -LiteralPath 'deps/boost-1.84.0' -PathType Container) -and
            -not (Test-Path -LiteralPath 'deps/boost_1_84_0' -PathType Container)) {
          Move-Item -LiteralPath 'deps/boost-1.84.0' -Destination 'deps/boost_1_84_0'
        }
      }
      # The GitHub release archive is modular; merge lib headers into boost/.
      if (-not (Test-Path -LiteralPath (Join-Path $env:BOOST_ROOT 'boost/version.hpp') -PathType Leaf)) {
        $headerRoot = Join-Path $env:BOOST_ROOT 'boost'
        New-Item -ItemType Directory -Force -Path $headerRoot | Out-Null
        foreach ($lib in Get-ChildItem (Join-Path $env:BOOST_ROOT 'libs') -Directory) {
          $include = Join-Path $lib.FullName 'include/boost'
          if (Test-Path -LiteralPath $include -PathType Container) {
            Get-ChildItem -LiteralPath $include -Force | Copy-Item -Destination $headerRoot -Recurse -Force
          }
        }
        Require-File (Join-Path $env:BOOST_ROOT 'boost/version.hpp')
      }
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
      'output/rime-install.bat')) { Require-File $path }
  Require-File (Join-Path $env:BOOST_ROOT 'boost/version.hpp')
  if (-not (Get-ChildItem 'output/data/opencc' -Filter 'TSCharacters.ocd*' -File -ErrorAction SilentlyContinue)) {
    throw 'Missing OpenCC data from the Rime build.'
  }

  $installerSource = Join-Path $repo "output/archives/EndfieldIME-$($env:PRODUCT_VERSION)-installer.exe"
  # Ensure the exact output expected from this invocation cannot be stale.
  if (Test-Path -LiteralPath $installerSource) { Remove-Item -LiteralPath $installerSource -Force }
  $worker = if ($Builder -eq 'xmake') { './xbuild.bat' } else { './build.bat' }
  Write-Host "Building EndfieldIME $($release.ArtifactVersion) with $Builder (x86/x64/ARM/ARM64/ARM64X)."
  Invoke-Checked $worker @('release', 'rebuild', 'arm64', 'weasel', 'installer')
  Require-File $installerSource

  # Inspect the actual installer, not just the output folder. Never run it here.
  $listing = & $sevenZip l -slt $installerSource
  if ($LASTEXITCODE -ne 0) { throw '7-Zip could not list the freshly built NSIS installer.' }
  . (Join-Path $PSScriptRoot 'Release-Payload.ps1')
  $bundleRoot = (Resolve-Path -LiteralPath 'output/bundled-data').Path
  $bundle = @(Get-ChildItem -LiteralPath $bundleRoot -Recurse -File | ForEach-Object {
    $_.FullName.Substring($bundleRoot.Length + 1)
  })
  Assert-InstallerListing $listing -BundledPaths $bundle

  $pdbs = @(Get-ChildItem 'output' -Filter '*.pdb' -Recurse -File | ForEach-Object {
    $_.FullName.Substring((Join-Path $repo 'output').Length + 1)
  })
  if ($pdbs.Count -eq 0) { throw 'No PDBs were produced by the Release build.' }
  $symbolStaging = Join-Path (Join-Path $repo 'output') ('.endfield-symbols-' + [guid]::NewGuid().ToString('N') + '.7z')
  try {
    Push-Location (Join-Path $repo 'output')
    try { Invoke-Checked $sevenZip (@('a', '-t7z', $symbolStaging) + $pdbs) } finally { Pop-Location }
    if (-not (Test-Path -LiteralPath $symbolStaging -PathType Leaf)) { throw '7-Zip did not create the symbol archive.' }
    . (Join-Path $PSScriptRoot 'Publish-ReleaseArtifacts.ps1')
    $published = Publish-ReleaseArtifacts -DistRoot (Join-Path $repo 'dist') -ArtifactVersion $release.ArtifactVersion -Builder $Builder -InstallerSource $installerSource -SymbolsSource $symbolStaging
  } finally {
    if (Test-Path -LiteralPath $symbolStaging -PathType Leaf) { Remove-Item -LiteralPath $symbolStaging -Force }
  }
  $destination = $published.Destination
  $installer = $published.InstallerPath
  Write-Host "Release outputs: $destination"
  if ($env:GITHUB_OUTPUT) {
    Add-Content -LiteralPath $env:GITHUB_OUTPUT -Encoding utf8 -Value @(
      "artifact_path=$destination", "installer_path=$installer", "artifact_version=$($release.ArtifactVersion)"
    )
  }
} finally {
  Pop-Location
}
