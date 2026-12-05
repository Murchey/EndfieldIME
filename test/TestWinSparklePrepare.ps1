$ErrorActionPreference = 'Stop'

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$SourceScript = Join-Path $RepoRoot 'scripts/release/Prepare-WinSparkle.ps1'
$BundledLicense = Join-Path $RepoRoot 'scripts/release/WinSparkle-COPYING.txt'
$PinnedVersion = '0.9.2'
$PinnedCommit = '9f43e81c1dfcdacd4e8f24a2503d332870ae6ab8'
$PinnedLicenseBlob = '82f82f62eeb056c3c7498cf67ac95a5176a1589e'
$MockSourceLicenseText = 'mock WinSparkle COPYING' + [Environment]::NewLine

$CacheRelativePaths = @(
  'x64/Release/WinSparkle.dll',
  'x64/Release/WinSparkle.lib',
  'Release/WinSparkle.dll',
  'Release/WinSparkle.lib',
  'COPYING'
)
$OutputTargets = @{
  'x64/Release/WinSparkle.dll' = 'output/WinSparkle.dll'
  'x64/Release/WinSparkle.lib' = 'lib64/WinSparkle.lib'
  'Release/WinSparkle.dll' = 'output/Win32/WinSparkle.dll'
  'Release/WinSparkle.lib' = 'lib/WinSparkle.lib'
  'COPYING' = 'output/WinSparkle-COPYING.txt'
}

$global:WSTest = $null

function Assert-True([bool]$Condition, [string]$Message) {
  if (-not $Condition) { throw "ASSERT: $Message" }
}

function Assert-Equal($Expected, $Actual, [string]$Message) {
  if ("$Expected" -cne "$Actual") { throw "ASSERT: $Message (expected '$Expected', got '$Actual')" }
}

function Assert-Throws([scriptblock]$Action, [string]$ExpectedError) {
  try { & $Action } catch {
    $message = $_.Exception.Message
    if ($message -notlike "*$ExpectedError*") {
      throw "ASSERT: expected an error containing '$ExpectedError', got '$message'"
    }
    return
  }
  throw "ASSERT: expected an error containing '$ExpectedError', but nothing was thrown."
}

function Assert-File([string]$Path, [string]$What) {
  $file = Get-Item -LiteralPath $Path -ErrorAction SilentlyContinue
  Assert-True ($null -ne $file -and -not $file.PSIsContainer -and $file.Length -gt 0) "$What is missing or empty: $Path"
}

function Get-FixtureCachePath([string]$Root) {
  $patch = Join-Path $Root 'bundled_winsparkle.patch'
  $patchHash = (Get-FileHash -LiteralPath $patch -Algorithm SHA256).Hash
  return Join-Path $Root "deps/winsparkle-$PinnedVersion-$patchHash"
}

function New-Fixture {
  param([switch]$Prebuilt)

  $root = Join-Path ([IO.Path]::GetTempPath()) ('endfield-winsparkle-test-' + [guid]::NewGuid().ToString('N'))
  $releaseDir = Join-Path $root 'scripts/release'
  New-Item -ItemType Directory -Force -Path $releaseDir | Out-Null
  New-Item -ItemType Directory -Force -Path (Join-Path $root 'output') | Out-Null
  New-Item -ItemType Directory -Force -Path (Join-Path $root 'deps') | Out-Null
  foreach ($target in $OutputTargets.Values) {
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent (Join-Path $root $target)) | Out-Null
  }
  Copy-Item -LiteralPath $SourceScript -Destination (Join-Path $releaseDir 'Prepare-WinSparkle.ps1')

  if ($Prebuilt) {
    Copy-Item -LiteralPath $BundledLicense -Destination (Join-Path $releaseDir 'WinSparkle-COPYING.txt')
    foreach ($target in @('output/WinSparkle.dll', 'lib64/WinSparkle.lib', 'output/Win32/WinSparkle.dll', 'lib/WinSparkle.lib')) {
      $path = Join-Path $root $target
      New-Item -ItemType Directory -Force -Path (Split-Path -Parent $path) | Out-Null
      [IO.File]::WriteAllText($path, "repository prebuilt $target")
    }
  }
  $patchText = 'diff --git a/mock.txt b/mock.txt' + [Environment]::NewLine + '+test patch' + [Environment]::NewLine
  [IO.File]::WriteAllText((Join-Path $root 'bundled_winsparkle.patch'), $patchText)
  return $root
}

function Remove-Fixture([string]$Root) {
  if ($Root -and (Test-Path -LiteralPath $Root)) { Remove-Item -LiteralPath $Root -Recurse -Force }
}

function Test-InFixture {
  param([switch]$Prebuilt, [scriptblock]$Body)

  $root = New-Fixture -Prebuilt:$Prebuilt
  try { & $Body $root } finally { Remove-Fixture $root }
}

function Add-MockCall([string]$Name, [object[]]$Arguments) {
  if ($null -eq $global:WSTest) { return }
  [void]$global:WSTest.Calls.Add("$Name $($Arguments -join ' ')")
}

function New-MockState {
  param([string]$Commit = $PinnedCommit, [string]$LicenseBlob = $PinnedLicenseBlob, [string]$CacheLicenseBlob = '')

  $global:WSTest = @{
    Calls = New-Object System.Collections.ArrayList
    CloneAttempts = 0
    InitCalls = 0
    RemoteListCalls = 0
    RemoteAddCalls = 0
    RemoteConfigured = $false
    FetchCalls = 0
    CommitAvailable = $false
    CheckoutCalls = 0
    HeadCommit = ''
    SubmoduleStatusCalls = 0
    SubmoduleAttempts = 0
    SubmoduleFailuresRemaining = 0
    SubmoduleSuccesses = 0
    SubmoduleComplete = $false
    ProbeErrors = 0
    RevParseCommit = $Commit
    LicenseBlob = $LicenseBlob
    CacheLicenseBlob = $CacheLicenseBlob
    HashObjectExitCode = 0
    ApplyChecks = 0
    ReverseChecks = 0
    ApplyCalls = 0
    PatchAlreadyApplied = $false
    NugetCalls = 0
    NugetWorkingDirectories = New-Object System.Collections.ArrayList
    MsbuildCalls = 0
    MsbuildPlatforms = New-Object System.Collections.ArrayList
  }
}

function Set-MockExit([int]$Code) {
  $global:LASTEXITCODE = $Code
}

function Get-GitRoot([string[]]$Arguments) {
  $index = [array]::IndexOf($Arguments, '-C')
  if ($index -ge 0 -and $index + 1 -lt $Arguments.Count) { return $Arguments[$index + 1] }
  return (Get-Location).Path
}

# The script under test resolves these names with Get-Command and invokes them
# through the call operator, so script-scope functions replace the real tools
# without touching PATH, downloading anything, or running a real build.
function git.exe {
  $a = @($args | ForEach-Object { [string]$_ })
  Add-MockCall 'git' $a
  $state = $global:WSTest
  if ($null -eq $state) { Set-MockExit 1; return }

  if ($a -contains 'clone') {
    $state.CloneAttempts++
    Set-MockExit 1
    return
  }

  if ($a -contains 'init') {
    $root = Get-GitRoot $a
    New-Item -ItemType Directory -Force -Path (Join-Path $root '.git') | Out-Null
    [IO.File]::WriteAllText((Join-Path $root 'COPYING'), $MockSourceLicenseText)
    [IO.File]::WriteAllText((Join-Path $root 'WinSparkle.sln'), "mock WinSparkle solution" + [Environment]::NewLine)
    $state.InitCalls++
    $state.RemoteConfigured = $false
    $state.CommitAvailable = $false
    $state.HeadCommit = ''
    Set-MockExit 0
    return
  }

  if ($a -contains 'remote' -and $a -contains 'add') {
    $state.RemoteAddCalls++
    $state.RemoteConfigured = $true
    Set-MockExit 0
    return
  }

  if ($a -contains 'remote') {
    $state.RemoteListCalls++
    if ($state.RemoteConfigured) { Write-Output 'origin' }
    Set-MockExit 0
    return
  }

  if ($a -contains 'cat-file') {
    if ($state.CommitAvailable) {
      Set-MockExit 0
    } else {
      # Native git writes expected "missing ref" diagnostics to stderr while
      # recovering an initial fetch. The script must not terminate on them.
      $state.ProbeErrors++
      Write-Error 'mock: cat-file cannot find the pinned commit'
      Set-MockExit 1
    }
    return
  }

  if ($a -contains 'fetch') {
    if ($a -notcontains 'refs/tags/v0.9.2:refs/tags/v0.9.2') { throw 'Expected the exact pinned tag fetch refspec.' }
    $state.FetchCalls++
    $state.CommitAvailable = $true
    Set-MockExit 0
    return
  }

  if ($a -contains 'checkout') {
    $state.CheckoutCalls++
    $state.HeadCommit = $a[$a.Count - 1]
    $state.CommitAvailable = $true
    Set-MockExit 0
    return
  }

  if ($a -contains 'rev-parse') {
    if ($state.RevParseCommit -ne $PinnedCommit) {
      Set-MockExit 0
      Write-Output $state.RevParseCommit
      return
    }
    if ($state.HeadCommit) {
      Set-MockExit 0
      Write-Output $state.HeadCommit
      return
    }
    # Native git reports an unborn HEAD on stderr; this is expected while
    # recovering an interrupted source cache.
    $state.ProbeErrors++
    Write-Error 'mock: HEAD is unborn'
    Set-MockExit 1
    return
  }

  if ($a -contains 'hash-object') {
    $path = $a[$a.Count - 1]
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
      Set-MockExit 1
      return
    }
    Set-MockExit $state.HashObjectExitCode
    if ($state.HashObjectExitCode -eq 0) {
      $blob = $state.LicenseBlob
      # The cache keeps the pre-seeded "cached COPYING" text until a rebuild
      # copies the valid source license over it. Model the bad cached blob only
      # for that initial content, so a rebuild legitimately recovers the cache.
      if ($state.CacheLicenseBlob -and $path -notmatch '[\\/]source[\\/]COPYING$') {
        if ([IO.File]::ReadAllText($path) -eq 'cached COPYING') { $blob = $state.CacheLicenseBlob }
      }
      Write-Output $blob
    }
    return
  }

  if ($a -contains 'submodule' -and $a -contains 'status') {
    $state.SubmoduleStatusCalls++
    Set-MockExit 0
    if (-not $state.SubmoduleComplete) { Write-Output '-000000 mock submodule (not initialized)' }
    return
  }

  if ($a -contains 'submodule' -and $a -contains 'update') {
    $state.SubmoduleAttempts++
    if ($state.SubmoduleFailuresRemaining -gt 0) {
      $state.SubmoduleFailuresRemaining--
      Set-MockExit 1
      return
    }
    $state.SubmoduleSuccesses++
    $state.SubmoduleComplete = $true
    Set-MockExit 0
    return
  }

  if ($a -contains 'apply') {
    $root = Get-GitRoot $a
    $patchFile = Join-Path $root 'bundled_winsparkle.patch'
    if (-not (Test-Path -LiteralPath $patchFile -PathType Leaf)) {
      Set-MockExit 1
      return
    }
    if ($a -contains '--reverse') {
      $state.ReverseChecks++
      Set-MockExit ($(if ($state.PatchAlreadyApplied) { 0 } else { 1 }))
      return
    }
    if ($a -contains '--check') {
      $state.ApplyChecks++
      Set-MockExit ($(if ($state.PatchAlreadyApplied) { 1 } else { 0 }))
      return
    }
    $state.ApplyCalls++
    Set-MockExit 0
    return
  }

  Set-MockExit 0
}

function nuget.exe {
  Add-MockCall 'nuget' @($args)
  if ($null -ne $global:WSTest) {
    $global:WSTest.NugetCalls++
    [void]$global:WSTest.NugetWorkingDirectories.Add((Get-Location).Path)
  }
  Set-MockExit 0
}

function msbuild.exe {
  $a = @($args | ForEach-Object { [string]$_ })
  Add-MockCall 'msbuild' $a
  $state = $global:WSTest
  if ($null -ne $state) {
    $state.MsbuildCalls++
    $platform = @($a | Where-Object { $_ -like '-p:Platform=*' })
    if ($platform.Count -gt 0) { [void]$state.MsbuildPlatforms.Add($platform[0].Substring($platform[0].IndexOf('=') + 1)) }
  }
  # The script now Push-Location into the source cache and passes a relative
  # WinSparkle.sln to nuget/msbuild, so the build root is the current location
  # unless a solution path with a parent directory is supplied.
  $solution = @($a | Where-Object { $_ -like '*.sln' })
  $buildRoot = (Get-Location).Path
  if ($solution.Count -gt 0) {
    $solutionDir = Split-Path -Parent $solution[0]
    if ($solutionDir) { $buildRoot = (Resolve-Path -LiteralPath $solutionDir).Path }
  }
  foreach ($relativePath in $CacheRelativePaths) {
    $path = Join-Path $buildRoot $relativePath
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $path) | Out-Null
    [IO.File]::WriteAllText($path, "mock built $relativePath")
  }
  Set-MockExit 0
}

function Invoke-WebRequest {
  Add-MockCall 'Invoke-WebRequest' @($args)
  throw 'ASSERT: the preparation script attempted network access through Invoke-WebRequest.'
}

function Invoke-RestMethod {
  Add-MockCall 'Invoke-RestMethod' @($args)
  throw 'ASSERT: the preparation script attempted network access through Invoke-RestMethod.'
}

function Invoke-Prepare([string]$Root, [hashtable]$Parameters) {
  & (Join-Path $Root 'scripts/release/Prepare-WinSparkle.ps1') @Parameters | Out-Null
}

function New-CacheLayout([string]$Root) {
  $cache = Get-FixtureCachePath $Root
  foreach ($relativePath in $CacheRelativePaths) {
    $path = Join-Path $cache $relativePath
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $path) | Out-Null
    [IO.File]::WriteAllText($path, "cached $relativePath")
  }
  return $cache
}

function Set-BuildMarker([string]$Cache, [string]$Value) {
  [IO.File]::WriteAllText((Join-Path $Cache 'build.ok'), $Value + [Environment]::NewLine)
}

function Assert-RepoOutputs([string]$Root) {
  foreach ($relativePath in $CacheRelativePaths) {
    Assert-File (Join-Path $Root $OutputTargets[$relativePath]) "Repository output for $relativePath"
  }
}

function Test-SourceSubmoduleFailurePreservesSource {
  Test-InFixture {
    param($root)
    New-MockState
    $global:WSTest.SubmoduleFailuresRemaining = 1
    $parameters = @{ Source = $true; NetworkRetries = 1 }
    $cache = Get-FixtureCachePath $root
    $cacheSource = Join-Path $cache 'source'
    $innerSourcePatch = Join-Path $cacheSource 'bundled_winsparkle.patch'
    $patchHash = (Get-FileHash -LiteralPath (Join-Path $root 'bundled_winsparkle.patch') -Algorithm SHA256).Hash

    Assert-Throws { Invoke-Prepare $root $parameters } 'Fetch WinSparkle submodules failed'

    Assert-True (Test-Path -LiteralPath (Join-Path $cacheSource '.git') -PathType Container) "First submodule failure must preserve the cached source: $cacheSource"
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $cache 'build.ok') -PathType Leaf)) 'A failed submodule update must not write build.ok.'
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $cache 'x64/Release/WinSparkle.dll') -PathType Leaf)) 'A failed submodule update must not leave partial cache outputs.'
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $cacheSource '.endfield-bundle-patch.ok') -PathType Leaf)) 'A failed submodule update must not mark the patch as applied.'
    Assert-Equal 0 $global:WSTest.ApplyCalls 'The patch must not be applied before the submodule succeeds.'
    Assert-Equal 0 $global:WSTest.NugetCalls 'NuGet restore must not run after a failed submodule update.'
    Assert-Equal 0 $global:WSTest.MsbuildCalls 'MSBuild must not run after a failed submodule update.'
    Assert-Equal 1 $global:WSTest.InitCalls 'The first attempt should initialize the source cache exactly once.'
    Assert-Equal 0 $global:WSTest.CloneAttempts 'The source cache must be reused through init/fetch, not git clone.'
    Assert-True ($global:WSTest.ProbeErrors -ge 2) 'The initial cat-file and unborn-HEAD probes must run and their stderr must not terminate the script.'

    $global:WSTest.SubmoduleFailuresRemaining = 0
    Invoke-Prepare $root $parameters

    Assert-Equal 1 $global:WSTest.InitCalls 'The second invocation must reuse the preserved source instead of re-initializing it.'
    Assert-Equal 1 $global:WSTest.RemoteAddCalls 'The second invocation must keep the existing origin remote.'
    Assert-True ($global:WSTest.RemoteListCalls -ge 2) 'The second invocation must inspect the preserved remote names.'
    Assert-True ($global:WSTest.RemoteConfigured) 'The preserved source must retain the origin remote.'
    Assert-Equal 1 $global:WSTest.FetchCalls 'A cached pinned commit must not be fetched again.'
    Assert-Equal 1 $global:WSTest.CheckoutCalls 'An already checked out pinned commit must not be checked out again.'
    Assert-True (Test-Path -LiteralPath $innerSourcePatch -PathType Leaf) 'The patch must be present in the preserved source.'
    $expectedPatch = [IO.File]::ReadAllText((Join-Path $root 'bundled_winsparkle.patch'))
    $actualPatch = [IO.File]::ReadAllText($innerSourcePatch)
    Assert-Equal $expectedPatch $actualPatch 'The patch in the preserved source must match the repository patch.'
    Assert-True ($global:WSTest.ApplyChecks -ge 1) 'The patch must be checked with git apply --check after recovery.'
    Assert-True ($global:WSTest.ApplyCalls -ge 1) 'The patch must be applied after recovery.'
    Assert-Equal $patchHash (Get-Content -LiteralPath (Join-Path $cacheSource '.endfield-bundle-patch.ok') -Raw).Trim() 'The patch marker must record the patch hash.'
    Assert-Equal $PinnedCommit ((Get-Content -LiteralPath (Join-Path $cache 'build.ok') -Raw).Trim()) 'build.ok must record the pinned commit.'
    Assert-Equal 1 $global:WSTest.NugetCalls 'NuGet restore must run exactly once.'
    foreach ($workingDirectory in $global:WSTest.NugetWorkingDirectories) {
      Assert-Equal $cacheSource $workingDirectory 'NuGet restore must run from the WinSparkle source cache.'
    }
    Assert-Equal 2 $global:WSTest.MsbuildCalls 'MSBuild must run for both x64 and Win32.'
    Assert-True ($global:WSTest.MsbuildPlatforms -contains 'x64') 'MSBuild must build the x64 platform.'
    Assert-True ($global:WSTest.MsbuildPlatforms -contains 'Win32') 'MSBuild must build the Win32 platform.'
    foreach ($relativePath in $CacheRelativePaths) {
      Assert-File (Join-Path $cache $relativePath) "Cached output $relativePath"
    }
    Assert-RepoOutputs $root
  }
}

function Test-WrongPinRejected {
  Test-InFixture {
    param($root)
    New-MockState -Commit '0000000000000000000000000000000000000000'
    $cache = Get-FixtureCachePath $root

    Assert-Throws { Invoke-Prepare $root @{ Source = $true; NetworkRetries = 1 } } $PinnedCommit

    Assert-True (-not (Test-Path -LiteralPath (Join-Path $cache 'build.ok') -PathType Leaf)) 'A wrong pin must not write build.ok.'
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $cache 'x64/Release/WinSparkle.dll') -PathType Leaf)) 'A wrong pin must not leave cache outputs.'
    Assert-Equal 0 $global:WSTest.SubmoduleAttempts 'A wrong pin must be rejected before submodules are updated.'
    Assert-Equal 0 $global:WSTest.ApplyCalls 'A wrong pin must be rejected before the patch is applied.'
    Assert-Equal 0 $global:WSTest.MsbuildCalls 'A wrong pin must be rejected before MSBuild runs.'
  }
}

function Test-ValidCacheReusedOffline {
  Test-InFixture {
    param($root)
    $cache = New-CacheLayout $root
    Set-BuildMarker $cache $PinnedCommit
    New-MockState

    Invoke-Prepare $root @{ Source = $true }

    Assert-Equal 0 $global:WSTest.InitCalls 'A valid build.ok cache must not initialize a source tree.'
    Assert-Equal 0 $global:WSTest.RemoteAddCalls 'A valid build.ok cache must not configure a remote.'
    Assert-Equal 0 $global:WSTest.FetchCalls 'A valid build.ok cache must not fetch.'
    Assert-Equal 0 $global:WSTest.NugetCalls 'A valid cache must not run NuGet restore.'
    Assert-Equal 0 $global:WSTest.MsbuildCalls 'A valid cache must not run MSBuild.'
    foreach ($relativePath in $CacheRelativePaths) {
      $cached = [IO.File]::ReadAllText((Join-Path $cache $relativePath))
      $copied = [IO.File]::ReadAllText((Join-Path $root $OutputTargets[$relativePath]))
      Assert-Equal $cached $copied "Output $relativePath must be copied from the valid cache."
    }
  }
}

function Test-StaleBuildMarkerNotTrusted {
  Test-InFixture {
    param($root)
    $cache = New-CacheLayout $root
    Set-BuildMarker $cache 'deadbeef'
    New-MockState
    $thrown = $null

    try { Invoke-Prepare $root @{ Source = $true; NetworkRetries = 1 } } catch { $thrown = $_.Exception.Message }

    if ($null -ne $thrown) {
      Assert-True ($thrown -match 'build\.ok|commit|cache') "A stale build.ok must be rejected with a cache/commit error, got: $thrown"
    } else {
      Assert-Equal 1 $global:WSTest.InitCalls 'A stale build.ok must trigger a source build instead of being trusted.'
      Assert-Equal $PinnedCommit ((Get-Content -LiteralPath (Join-Path $cache 'build.ok') -Raw).Trim()) 'A rebuild must rewrite build.ok with the pinned commit.'
      Assert-RepoOutputs $root
    }
  }
}

function Test-CacheLicenseRecovery {
  Test-InFixture {
    param($root)
    $cache = New-CacheLayout $root
    Set-BuildMarker $cache $PinnedCommit
    New-MockState -CacheLicenseBlob 'deadbeef'
    $cacheSource = Join-Path $cache 'source'

    Invoke-Prepare $root @{ Source = $true; NetworkRetries = 1 }

    Assert-Equal 1 $global:WSTest.InitCalls 'A bad cached license must trigger a source rebuild instead of being trusted.'
    Assert-Equal 1 $global:WSTest.NugetCalls 'Rebuilding after a bad cached license must restore NuGet packages.'
    foreach ($workingDirectory in $global:WSTest.NugetWorkingDirectories) {
      Assert-Equal $cacheSource $workingDirectory 'NuGet restore must run from the WinSparkle source cache.'
    }
    Assert-Equal $PinnedCommit ((Get-Content -LiteralPath (Join-Path $cache 'build.ok') -Raw).Trim()) 'A rebuild must rewrite build.ok with the pinned commit.'
    Assert-True (([IO.File]::ReadAllText((Join-Path $cache 'COPYING'))) -ne 'cached COPYING') 'The rebuild must replace the bad cached COPYING with the valid source license.'
    Assert-File (Join-Path $root 'output/WinSparkle-COPYING.txt') 'Recovered repository license'
    Assert-RepoOutputs $root
  }
}

function Test-InvalidSourceLicenseRejected {
  Test-InFixture {
    param($root)
    $cache = Get-FixtureCachePath $root
    New-MockState -LicenseBlob 'deadbeef'

    Assert-Throws { Invoke-Prepare $root @{ Source = $true; NetworkRetries = 1 } } 'WinSparkle COPYING is missing'

    Assert-Equal 1 $global:WSTest.InitCalls 'An invalid source license must be rejected after initializing the source cache.'
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $cache 'build.ok') -PathType Leaf)) 'An invalid source license must not write build.ok.'
    Assert-Equal 0 $global:WSTest.SubmoduleAttempts 'An invalid source license must be rejected before submodule downloads.'
    Assert-Equal 0 $global:WSTest.ApplyCalls 'An invalid source license must be rejected before applying the patch.'
    Assert-Equal 0 $global:WSTest.MsbuildCalls 'An invalid source license must be rejected before MSBuild runs.'
  }
}

function Test-ZeroByteCacheOutputRebuilds {
  Test-InFixture {
    param($root)
    $cache = New-CacheLayout $root
    Set-BuildMarker $cache $PinnedCommit
    [IO.File]::WriteAllText((Join-Path $cache 'x64/Release/WinSparkle.dll'), '')
    New-MockState
    $cacheSource = Join-Path $cache 'source'

    Invoke-Prepare $root @{ Source = $true; NetworkRetries = 1 }

    Assert-Equal 1 $global:WSTest.InitCalls 'A zero-byte cached output must trigger a source rebuild instead of being trusted.'
    Assert-Equal 1 $global:WSTest.NugetCalls 'A rebuild after a zero-byte cache output must restore NuGet packages.'
    foreach ($workingDirectory in $global:WSTest.NugetWorkingDirectories) {
      Assert-Equal $cacheSource $workingDirectory 'NuGet restore must run from the WinSparkle source cache.'
    }
    Assert-Equal $PinnedCommit ((Get-Content -LiteralPath (Join-Path $cache 'build.ok') -Raw).Trim()) 'A rebuild must rewrite build.ok with the pinned commit.'
    Assert-File (Join-Path $cache 'x64/Release/WinSparkle.dll') 'Rebuilt x64 cache output'
    Assert-File (Join-Path $root 'output/WinSparkle.dll') 'Rebuilt repository x64 output'
  }
}

function Test-AlreadyAppliedPatchRecovered {
  Test-InFixture {
    param($root)
    New-MockState
    $parameters = @{ Source = $true; NetworkRetries = 1 }
    $cache = Get-FixtureCachePath $root
    $cacheSource = Join-Path $cache 'source'
    $patchHash = (Get-FileHash -LiteralPath (Join-Path $root 'bundled_winsparkle.patch') -Algorithm SHA256).Hash

    Invoke-Prepare $root $parameters
    Assert-Equal 1 $global:WSTest.ApplyCalls 'The initial build must apply the patch once.'

    $applyCalls = $global:WSTest.ApplyCalls
    Remove-Item -LiteralPath (Join-Path $cacheSource '.endfield-bundle-patch.ok') -Force
    Remove-Item -LiteralPath (Join-Path $cache 'build.ok') -Force
    $global:WSTest.PatchAlreadyApplied = $true

    Invoke-Prepare $root $parameters

    Assert-Equal $applyCalls $global:WSTest.ApplyCalls 'A patch already present in the source must not be applied a second time.'
    Assert-True ($global:WSTest.ReverseChecks -ge 1) 'An already-applied patch must be confirmed with git apply --reverse --check.'
    Assert-Equal $patchHash (Get-Content -LiteralPath (Join-Path $cacheSource '.endfield-bundle-patch.ok') -Raw).Trim() 'Recovering an already-applied patch must restore the patch marker.'
    Assert-RepoOutputs $root
  }
}

function Test-PrebuiltUsesBundledLicenseOffline {
  Test-InFixture -Prebuilt {
    param($root)
    New-MockState
    $stale = 'stale output license that must be replaced'
    [IO.File]::WriteAllText((Join-Path $root 'output/WinSparkle-COPYING.txt'), $stale)

    Invoke-Prepare $root @{ PrebuiltWinSparkle = $true }

    Assert-Equal 0 $global:WSTest.InitCalls 'The prebuilt path must not initialize WinSparkle source.'
    Assert-Equal 0 $global:WSTest.CloneAttempts 'The prebuilt path must not clone.'
    Assert-Equal 0 $global:WSTest.RemoteAddCalls 'The prebuilt path must not configure a remote.'
    Assert-Equal 0 $global:WSTest.FetchCalls 'The prebuilt path must not fetch.'
    Assert-Equal 0 $global:WSTest.NugetCalls 'The prebuilt path must not restore NuGet packages.'
    Assert-Equal 0 $global:WSTest.MsbuildCalls 'The prebuilt path must not run MSBuild.'
    Assert-Equal 0 @($global:WSTest.Calls | Where-Object { $_ -like 'Invoke-WebRequest*' -or $_ -like 'Invoke-RestMethod*' }).Count 'The prebuilt path must not use HTTP cmdlets.'
    $expected = [Convert]::ToBase64String([IO.File]::ReadAllBytes($BundledLicense))
    $actual = [Convert]::ToBase64String([IO.File]::ReadAllBytes((Join-Path $root 'output/WinSparkle-COPYING.txt')))
    Assert-Equal $expected $actual 'The prebuilt path must overwrite output with the bundled COPYING license.'
  }

  Test-InFixture -Prebuilt {
    param($root)
    New-MockState
    $previous = $env:ENDFIELD_WINSPARKLE_PREBUILT
    try {
      $env:ENDFIELD_WINSPARKLE_PREBUILT = '1'
      Invoke-Prepare $root @{}
    } finally {
      $env:ENDFIELD_WINSPARKLE_PREBUILT = $previous
    }
    Assert-Equal 0 $global:WSTest.InitCalls 'The environment-variable prebuilt path must not initialize source.'
    Assert-Equal 0 $global:WSTest.MsbuildCalls 'The environment-variable prebuilt path must not run MSBuild.'
    Assert-File (Join-Path $root 'output/WinSparkle-COPYING.txt') 'Environment-variable prebuilt output license'
  }
}

function Test-PrebuiltRejectsInvalidInputs {
  Test-InFixture -Prebuilt {
    param($root)
    New-MockState -LicenseBlob 'deadbeef'
    [IO.File]::WriteAllText((Join-Path $root 'output/WinSparkle-COPYING.txt'), 'stale')
    Assert-Throws { Invoke-Prepare $root @{ PrebuiltWinSparkle = $true } } 'does not match'
    Assert-Equal 'stale' ([IO.File]::ReadAllText((Join-Path $root 'output/WinSparkle-COPYING.txt')).Trim()) 'An invalid bundled license must not replace the existing output license.'
  }

  Test-InFixture -Prebuilt {
    param($root)
    New-MockState
    Remove-Item -LiteralPath (Join-Path $root 'lib64/WinSparkle.lib') -Force
    Assert-Throws { Invoke-Prepare $root @{ PrebuiltWinSparkle = $true } } 'missing'
  }

  Test-InFixture -Prebuilt {
    param($root)
    New-MockState
    Assert-Throws { Invoke-Prepare $root @{ Source = $true; PrebuiltWinSparkle = $true } } 'Choose either'
    Assert-Equal 0 $global:WSTest.InitCalls 'Conflicting mode flags must be rejected before any work.'
    Assert-Equal 0 $global:WSTest.CloneAttempts 'Conflicting mode flags must be rejected before any work.'
  }
}

$testCases = @(
  @{ Name = 'Source: first submodule failure preserves source and the second invocation completes'; Body = { Test-SourceSubmoduleFailurePreservesSource } },
  @{ Name = 'Source: wrong pinned commit is rejected before any build step'; Body = { Test-WrongPinRejected } },
  @{ Name = 'Cache: valid build.ok is reused offline'; Body = { Test-ValidCacheReusedOffline } },
  @{ Name = 'Cache: stale build.ok is not trusted'; Body = { Test-StaleBuildMarkerNotTrusted } },
  @{ Name = 'Cache: a bad cached license rebuilds from the valid pinned source'; Body = { Test-CacheLicenseRecovery } },
  @{ Name = 'Cache: an invalid source license is rejected'; Body = { Test-InvalidSourceLicenseRejected } },
  @{ Name = 'Cache: a zero-byte output rebuilds'; Body = { Test-ZeroByteCacheOutputRebuilds } },
  @{ Name = 'Source: an already-applied patch is recognized and its marker restored'; Body = { Test-AlreadyAppliedPatchRecovered } },
  @{ Name = 'Prebuilt: bundled license is verified and copied without network'; Body = { Test-PrebuiltUsesBundledLicenseOffline } },
  @{ Name = 'Prebuilt: bad license, missing binary and conflicting flags are rejected'; Body = { Test-PrebuiltRejectsInvalidInputs } }
)

$failures = New-Object System.Collections.ArrayList
foreach ($testCase in $testCases) {
  try {
    & $testCase.Body
    Write-Host "PASS $($testCase.Name)"
  } catch {
    [void]$failures.Add("$($testCase.Name): $($_.Exception.Message)")
    Write-Host "FAIL $($testCase.Name): $($_.Exception.Message)" -ForegroundColor Red
    Write-Host $_.ScriptStackTrace -ForegroundColor DarkGray
  }
}

$global:WSTest = $null
if ($failures.Count -gt 0) {
  Write-Host "$($failures.Count) WinSparkle preparation test case(s) failed:" -ForegroundColor Red
  foreach ($failure in $failures) { Write-Host "  $failure" -ForegroundColor Red }
  exit 1
}
Write-Host "WinSparkle preparation tests passed ($($testCases.Count) cases)."
