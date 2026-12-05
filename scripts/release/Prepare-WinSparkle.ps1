[CmdletBinding()]
param(
  [switch]$Source,
  [switch]$PrebuiltWinSparkle,
  [string]$GitHubProxy = $env:ENDFIELD_GITHUB_PROXY,
  [ValidateRange(1, 10)][int]$NetworkRetries = 4
)

$ErrorActionPreference = 'Stop'
$version = '0.9.2'
$commit = '9f43e81c1dfcdacd4e8f24a2503d332870ae6ab8'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$patch = Join-Path $repo 'bundled_winsparkle.patch'
$patchHash = (Get-FileHash -LiteralPath $patch -Algorithm SHA256).Hash
$cache = Join-Path $repo "deps/winsparkle-$version-$patchHash"
$sourceDir = Join-Path $cache 'source'
$buildMarker = Join-Path $cache 'build.ok'
$licenseBlobExpected = '82f82f62eeb056c3c7498cf67ac95a5176a1589e'
if ($GitHubProxy) {
  $GitHubProxy = $GitHubProxy.TrimEnd('/')
  if ($GitHubProxy -notmatch '^https?://[^/]+$') { throw "Invalid GitHub proxy URL: $GitHubProxy" }
}
$files = @{
  'x64/Release/WinSparkle.dll' = 'output/WinSparkle.dll'
  'x64/Release/WinSparkle.lib' = 'lib64/WinSparkle.lib'
  'Release/WinSparkle.dll' = 'output/Win32/WinSparkle.dll'
  'Release/WinSparkle.lib' = 'lib/WinSparkle.lib'
  'COPYING' = 'output/WinSparkle-COPYING.txt'
}

if ($Source -and $PrebuiltWinSparkle) { throw 'Choose either -Source or -PrebuiltWinSparkle.' }
if (-not $Source -and ($PrebuiltWinSparkle -or $env:ENDFIELD_WINSPARKLE_PREBUILT -eq '1')) {
  # Explicit opt-in uses the repository binaries, which predate the source pin.
  foreach ($relativePath in $files.Keys) {
    if ($relativePath -eq 'COPYING') { continue }
    $target = Join-Path $repo $files[$relativePath]
    $file = Get-Item -LiteralPath $target -ErrorAction SilentlyContinue
    if (-not $file -or $file.PSIsContainer -or $file.Length -eq 0) {
      throw "Repository WinSparkle binary is missing: $target"
    }
  }
  # The license is committed with the prebuilt libraries so this path needs no
  # network, and it is verified even if an older output copy already exists.
  $licenseSource = Join-Path $PSScriptRoot 'WinSparkle-COPYING.txt'
  $licenseBlob = & git.exe hash-object $licenseSource
  if ($LASTEXITCODE -ne 0 -or $licenseBlob -ne '82f82f62eeb056c3c7498cf67ac95a5176a1589e') {
    throw 'Bundled WinSparkle COPYING does not match the pinned commit.'
  }
  Copy-Item -LiteralPath $licenseSource -Destination (Join-Path $repo 'output/WinSparkle-COPYING.txt') -Force
  Write-Warning "Using repository WinSparkle binaries; their versions differ from source version $version. This avoids the WinSparkle source download."
  return
}

function Invoke-Checked([string]$File, [string[]]$Arguments) {
  & $File @Arguments
  if ($LASTEXITCODE -ne 0) { throw "$File exited with code $LASTEXITCODE." }
}

function Invoke-Retry {
  param([string]$File, [string[]]$Arguments, [string]$Operation)
  for ($attempt = 1; $attempt -le $NetworkRetries; $attempt++) {
    # Windows PowerShell 5 converts native stderr into errors; temporarily
    # collect those diagnostics so the exit code drives the bounded retry.
    $previousPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try { & $File @Arguments }
    finally { $ErrorActionPreference = $previousPreference }
    $exitCode = $LASTEXITCODE
    if ($exitCode -eq 0) { return }
    if ($attempt -lt $NetworkRetries) {
      $delay = [Math]::Min(2 * $attempt, 10)
      Write-Warning "$Operation failed with exit code $exitCode (attempt $attempt/$NetworkRetries); retrying in $delay seconds. Completed downloads and submodules are retained."
      Start-Sleep -Seconds $delay
    }
  }
  throw "$Operation failed after $NetworkRetries attempts. Source cache retained at $sourceDir. Correct the network/proxy and rerun."
}

function Test-SubmoduleStatus {
  param([string]$Root)
  $previousPreference = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  try { $lines = @(& git.exe -C $Root submodule status --recursive 2>$null) }
  finally { $ErrorActionPreference = $previousPreference }
  if ($LASTEXITCODE -ne 0) { return $false }
  foreach ($line in $lines) {
    if ($line -match '^[+-U]') { return $false }
  }
  return $true
}

$buildOk = $false
if (Test-Path -LiteralPath $buildMarker -PathType Leaf) {
  $buildOk = ((Get-Content -LiteralPath $buildMarker -Raw).Trim() -eq $commit)
  foreach ($relativePath in $files.Keys) {
    $cachedFile = Get-Item -LiteralPath (Join-Path $cache $relativePath) -ErrorAction SilentlyContinue
    if (-not $cachedFile -or $cachedFile.PSIsContainer -or $cachedFile.Length -eq 0) {
      $buildOk = $false
    }
  }
  if ($buildOk) {
    $cachedLicenseBlob = & git.exe -C $repo hash-object (Join-Path $cache 'COPYING')
    if ($LASTEXITCODE -ne 0 -or $cachedLicenseBlob -ne $licenseBlobExpected) { $buildOk = $false }
  }
}
if (-not $buildOk) {
  foreach ($command in @('git.exe', 'nuget.exe', 'msbuild.exe')) {
    if (-not (Get-Command $command -ErrorAction SilentlyContinue)) {
      throw "$command is required to build pinned WinSparkle. Use a VS developer shell with NuGet CLI."
    }
  }
  New-Item -ItemType Directory -Force -Path $cache | Out-Null
  $gitConfig = @('-c', 'core.autocrlf=false', '-c', 'http.lowSpeedLimit=1', '-c', 'http.lowSpeedTime=60')
  if ($GitHubProxy) {
    $gitConfig += @('-c', "url.$GitHubProxy/https://github.com/.insteadOf=https://github.com/")
  }
  if (-not (Test-Path -LiteralPath (Join-Path $sourceDir '.git') -PathType Container)) {
    New-Item -ItemType Directory -Force -Path $sourceDir | Out-Null
    Invoke-Retry 'git.exe' ($gitConfig + @('-C', $sourceDir, 'init')) 'Initialize WinSparkle source cache'
  }
  Invoke-Checked 'git.exe' @('-C', $sourceDir, 'config', 'core.autocrlf', 'false')
  # init or remote setup can be interrupted. Ensure the remote exists before
  # fetching; the command is idempotent for a previously interrupted run.
  $remoteNames = @(& git.exe -C $sourceDir remote)
  if ($LASTEXITCODE -ne 0) { throw "Cannot inspect WinSparkle remotes in $sourceDir." }
  if ($remoteNames -notcontains 'origin') {
    Invoke-Checked 'git.exe' ($gitConfig + @('-C', $sourceDir, 'remote', 'add', 'origin', 'https://github.com/vslavik/winsparkle.git'))
  }
  # Missing refs and an unborn HEAD are expected while recovering an initial
  # fetch. PowerShell 5 treats redirected native stderr as terminating under
  # Stop, so silence those expected diagnostics without hiding the exit code.
  $previousPreference = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  try { & git.exe -C $sourceDir cat-file -e "$commit^{commit}" 2>$null }
  finally { $ErrorActionPreference = $previousPreference }
  if ($LASTEXITCODE -ne 0) {
    Invoke-Retry 'git.exe' ($gitConfig + @('-C', $sourceDir, 'fetch', '--depth=1', 'origin', "refs/tags/v${version}:refs/tags/v${version}")) 'Fetch pinned WinSparkle tag'
  }
  $previousPreference = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  try { $head = & git.exe -C $sourceDir rev-parse HEAD 2>$null }
  finally { $ErrorActionPreference = $previousPreference }
  if ($LASTEXITCODE -ne 0) { $head = '' }
  if ($head -ne $commit) {
    Invoke-Checked 'git.exe' ($gitConfig + @('-C', $sourceDir, 'checkout', '--detach', $commit))
  }
  $resolved = & git.exe -C $sourceDir rev-parse HEAD
  if ($LASTEXITCODE -ne 0 -or $resolved -ne $commit) { throw "WinSparkle v$version resolved to '$resolved'; expected $commit." }
  $license = Join-Path $sourceDir 'COPYING'
  $sourceDirLicenseBlob = & git.exe hash-object $license
  if ($LASTEXITCODE -ne 0 -or $sourceDirLicenseBlob -ne $licenseBlobExpected) {
    throw 'WinSparkle COPYING is missing or does not match the pinned source.'
  }
  if (-not (Test-SubmoduleStatus $sourceDir)) {
    Invoke-Retry 'git.exe' ($gitConfig + @('-C', $sourceDir, 'submodule', 'update', '--init', '--recursive', '--jobs', '1')) 'Fetch WinSparkle submodules'
  }
  if (-not (Test-SubmoduleStatus $sourceDir)) { throw "WinSparkle submodules remain incomplete. Cached source is at $sourceDir; rerun to continue." }
  $sourceDirPatch = Join-Path $sourceDir 'bundled_winsparkle.patch'
  if (-not (Test-Path -LiteralPath (Join-Path $sourceDir '.endfield-bundle-patch.ok') -PathType Leaf)) {
    Copy-Item -LiteralPath $patch -Destination $sourceDirPatch -Force
    & git.exe -C $sourceDir apply --check $sourceDirPatch
    if ($LASTEXITCODE -eq 0) {
      Invoke-Checked 'git.exe' @('-C', $sourceDir, 'apply', $sourceDirPatch)
    } else {
      & git.exe -C $sourceDir apply --reverse --check $sourceDirPatch
      if ($LASTEXITCODE -ne 0) { throw "Pinned WinSparkle patch cannot be applied; inspect source cache $sourceDir." }
    }
    Set-Content -LiteralPath (Join-Path $sourceDir '.endfield-bundle-patch.ok') -Value $patchHash -Encoding Ascii
  } elseif ((Get-Content -LiteralPath (Join-Path $sourceDir '.endfield-bundle-patch.ok') -Raw).Trim() -ne $patchHash) {
    throw "WinSparkle patch changed; remove or inspect source cache $sourceDir before rebuilding."
  }
  Push-Location -LiteralPath $sourceDir
  $oldNugetPackages = $env:NUGET_PACKAGES
  try {
    # Keep NuGet downloads with the source cache so subsequent runs can resume
    # without re-downloading packages into the per-user global cache.
    $env:NUGET_PACKAGES = Join-Path $cache 'nuget-packages'
    Invoke-Retry 'nuget.exe' @('restore', 'WinSparkle.sln', '-NonInteractive') 'Restore WinSparkle NuGet packages'
    foreach ($platform in @('x64', 'Win32')) {
      Invoke-Checked 'msbuild.exe' @('-m', '-t:Build', '-p:Configuration=Release', "-p:Platform=$platform", 'WinSparkle.sln')
    }
  } finally {
    $env:NUGET_PACKAGES = $oldNugetPackages
    Pop-Location
  }
  foreach ($relativePath in $files.Keys) {
    $file = Get-Item -LiteralPath (Join-Path $sourceDir $relativePath)
    if ($file.PSIsContainer -or $file.Length -eq 0) { throw "Invalid WinSparkle output: $relativePath" }
    $target = Join-Path $cache $relativePath
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
    Copy-Item -LiteralPath $file.FullName -Destination $target -Force
  }
  Set-Content -LiteralPath $buildMarker -Value $commit -Encoding Ascii
}

$licenseBlob = & git.exe -C $repo hash-object (Join-Path $cache 'COPYING')
if ($LASTEXITCODE -ne 0 -or $licenseBlob -ne '82f82f62eeb056c3c7498cf67ac95a5176a1589e') {
  throw "Invalid cached WinSparkle license. Remove the dedicated cache directory and retry: $cache"
}
foreach ($relativePath in $files.Keys) {
  $file = Get-Item -LiteralPath (Join-Path $cache $relativePath)
  if ($file.PSIsContainer -or $file.Length -eq 0) { throw "Invalid cached WinSparkle output: $relativePath" }
  Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $repo $files[$relativePath]) -Force
}
Write-Host "Prepared pinned WinSparkle $version ($commit) and its COPYING license."
