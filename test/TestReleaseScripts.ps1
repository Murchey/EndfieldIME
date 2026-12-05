$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot '../scripts/release/Release-Version.ps1')
. (Join-Path $PSScriptRoot '../scripts/release/Release-Payload.ps1')

function Assert-Rejected([scriptblock]$Action, [string]$ExpectedError) {
  try { & $Action } catch {
    if ($_.Exception.Message -notlike "*$ExpectedError*") { throw }
    return
  }
  throw "Expected an error containing '$ExpectedError'."
}

foreach ($case in @(
  @{ Input = 'V1.0.0'; Expected = 'v1.0.0' },
  @{ Input = ' V1.0.0-rc.1 '; Expected = 'v1.0.0-rc.1' },
  @{ Input = 'v1.0.0'; Expected = 'v1.0.0' },
  @{ Input = '1.0.0'; Expected = '1.0.0' }
)) {
  $tag = Normalize-ManualReleaseTag $case.Input
  if ($tag -cne $case.Expected -or (Get-ReleaseVersion $tag).ArtifactVersion -cne $case.Expected) {
    throw "Manual release tag normalization failed for '$($case.Input)'."
  }
}

$stable = Get-ReleaseVersion 'v12.34.56'
if ($stable.Version -ne '12.34.56' -or $stable.ArtifactVersion -ne 'v12.34.56' -or $stable.Build -ne 0 -or $stable.Prerelease) {
  throw 'Stable tag did not resolve to the expected resource and artifact versions.'
}
$rc = Get-ReleaseVersion '1.0.0-rc.1'
if ($rc.Version -ne '1.0.0' -or $rc.ArtifactVersion -ne '1.0.0-rc.1' -or -not $rc.Prerelease) {
  throw 'Prerelease tag lost version or prerelease metadata.'
}
$defaultVersion = (Get-Content -LiteralPath (Join-Path $PSScriptRoot '../VERSION') -Raw).Trim()
if ((Get-ReleaseVersion '').Version -ne $defaultVersion) { throw 'Non-tag default must come from VERSION.' }
foreach ($tag in @('latest', 'V1.2.3', 'v1.2', 'v01.2.3', 'v1.2.3-rc..1', 'v1.2.3/../../payload', "v1.2.3$([char]10)")) {
  Assert-Rejected { Get-ReleaseVersion $tag } 'Invalid release tag'
}
Assert-Rejected { Get-ReleaseVersion 'v65536.2.3' } 'cannot exceed 65535'

. (Join-Path $PSScriptRoot '../scripts/release/Publish-ReleaseArtifacts.ps1')
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ('endfield-release-test-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot | Out-Null
try {
  $inputInstaller = Join-Path $testRoot 'installer.exe'
  $inputSymbols = Join-Path $testRoot 'symbols.7z'
  [IO.File]::WriteAllText($inputInstaller, 'installer fixture')
  [IO.File]::WriteAllText($inputSymbols, 'symbols fixture')
  $dist = Join-Path $testRoot 'dist'
  $first = Publish-ReleaseArtifacts -DistRoot $dist -ArtifactVersion 'v1.2.3' -Builder msbuild -InstallerSource $inputInstaller -SymbolsSource $inputSymbols
  $second = Publish-ReleaseArtifacts -DistRoot $dist -ArtifactVersion 'v1.2.3' -Builder xmake -InstallerSource $inputInstaller -SymbolsSource $inputSymbols
  foreach ($path in @($first.InstallerPath, $first.SymbolsPath, $first.ChecksumPath, $second.InstallerPath, $second.SymbolsPath, $second.ChecksumPath)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing release artifact: $path" }
  }
  foreach ($result in @($first, $second)) {
    $entries = @(Get-Content -LiteralPath $result.ChecksumPath)
    if ($entries.Count -ne 2) { throw 'Checksum manifest must contain two entries.' }
    foreach ($line in $entries) {
      $parts = $line -split '  ', 2
      $file = Join-Path $result.Destination $parts[1]
      if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant() -ne $parts[0]) { throw 'Checksum mismatch.' }
    }
  }
  Assert-Rejected { Publish-ReleaseArtifacts -DistRoot $dist -ArtifactVersion 'v1.2.3' -Builder msbuild -InstallerSource $inputInstaller -SymbolsSource (Join-Path $testRoot 'missing.7z') } 'Cannot find path'
  if (-not (Test-Path -LiteralPath $first.ChecksumPath)) { throw 'Failed publication changed the previous release.' }
} finally {
  if (Test-Path -LiteralPath $testRoot) { Remove-Item -LiteralPath $testRoot -Recurse -Force }
}


$validListing = @(
  'Path = example-installer.exe', 'Type = Nsis', '----------',
  'Path = $INSTDIR\endfieldime.dll', 'Path = $INSTDIR\endfieldimex64.dll', 'Path = $INSTDIR\endfieldimeARM.dll',
  'Path = $INSTDIR\endfieldimeARM64.dll', 'Path = $INSTDIR\endfieldimeARM64X.dll',
  'Path = $INSTDIR\WeaselSetup.exe', 'Path = $INSTDIR\EndfieldIMEServer.exe', 'Path = $INSTDIR\WeaselDeployer.exe',
  'Path = $INSTDIR\WeaselLanguageProfile.ps1', 'Path = $INSTDIR\rime.dll', 'Path = $INSTDIR\WinSparkle.dll',
  'Path = $INSTDIR\WinSparkle-COPYING.txt', 'Path = $INSTDIR\Saira-OFL.txt',
  'Path = $INSTDIR\rime-install.bat', 'Path = $INSTDIR/data/weasel.yaml', 'Path = $INSTDIR/data/default.yaml', 'Path = $INSTDIR/data/bundle.sha256', 'Path = $INSTDIR/schema-licenses/PROVENANCE.md',
  'Path = $INSTDIR/data/rime_ice.schema.yaml',
  'Path = $INSTDIR/data/double_pinyin.schema.yaml',
  'Path = $INSTDIR/data/double_pinyin_abc.schema.yaml',
  'Path = $INSTDIR/data/double_pinyin_flypy.schema.yaml',
  'Path = $INSTDIR/data/double_pinyin_jiajia.schema.yaml',
  'Path = $INSTDIR/data/double_pinyin_mspy.schema.yaml',
  'Path = $INSTDIR/data/double_pinyin_sogou.schema.yaml',
  'Path = $INSTDIR/data/double_pinyin_ziguang.schema.yaml',
  'Path = $INSTDIR/data/wubi86_jidian.schema.yaml',
  'Path = $INSTDIR/data/opencc/TSCharacters.ocd2'
)
Assert-InstallerListing $validListing
Assert-InstallerListing ($validListing.Replace('$INSTDIR\', '').Replace('$INSTDIR/', ''))
Assert-Rejected { Assert-InstallerListing $validListing -BundledPaths @('default.yaml') } 'does not match'
Assert-Rejected { Assert-InstallerListing ($validListing -replace 'Type = Nsis', 'Type = 7z') } 'not an NSIS installer'
foreach ($missing in @('endfieldimeARM64X.dll', 'EndfieldIMEServer.exe', 'WinSparkle-COPYING.txt', 'Saira-OFL.txt', 'WeaselLanguageProfile.ps1', 'TSCharacters.ocd2')) {
  $incomplete = @($validListing | Where-Object { -not $_.EndsWith($missing) })
  Assert-Rejected { Assert-InstallerListing $incomplete } 'The installer is missing'
}
Write-Host 'Release script tests passed (version validation and NSIS payload validation).'