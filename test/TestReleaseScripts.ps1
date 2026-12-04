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

$stable = Get-ReleaseVersion 'v12.34.56'
if ($stable.Version -ne '12.34.56' -or $stable.ArtifactVersion -ne 'v12.34.56' -or $stable.Build -ne 0 -or $stable.Prerelease) {
  throw 'Stable tag did not resolve to the expected resource and artifact versions.'
}
$rc = Get-ReleaseVersion '0.17.4-rc.1'
if ($rc.Version -ne '0.17.4' -or $rc.ArtifactVersion -ne '0.17.4-rc.1' -or -not $rc.Prerelease) {
  throw 'Prerelease tag lost version or prerelease metadata.'
}
$defaultVersion = (Get-Content -LiteralPath (Join-Path $PSScriptRoot '../VERSION') -Raw).Trim()
if ((Get-ReleaseVersion '').Version -ne $defaultVersion) { throw 'Non-tag default must come from VERSION.' }
foreach ($tag in @('latest', 'V1.2.3', 'v1.2', 'v01.2.3', 'v1.2.3-rc..1', 'v1.2.3/../../payload', "v1.2.3$([char]10)")) {
  Assert-Rejected { Get-ReleaseVersion $tag } 'Invalid release tag'
}
Assert-Rejected { Get-ReleaseVersion 'v65536.2.3' } 'cannot exceed 65535'

# The packaged files must remain under the project-root dist version directory.
$driverText = Get-Content -LiteralPath (Join-Path $PSScriptRoot '../scripts/release/Build-Release.ps1') -Raw
if (-not $driverText.Contains('Join-Path $repo "dist/$($release.ArtifactVersion)"')) {
  throw 'Release artifacts must be written under dist/<version>.'
}
if (-not $driverText.Contains('SHA256SUMS-xmake.txt')) {
  throw 'Alternative builders must not overwrite the MSBuild checksum file.'
}
if (-not $driverText.Contains('$nameSuffix-windows-installer.exe') -or
    -not $driverText.Contains('$nameSuffix-symbols.7z')) {
  throw 'Alternative builders need unique installer and symbol names.'
}
if (-not $driverText.Contains('$stagedSymbols') -or
    -not $driverText.Contains('Move-Item -LiteralPath (Join-Path $staging $name)')) {
  throw 'Release artifacts must be staged before publishing.'
}

$validListing = @(
  'Path = example-installer.exe', 'Type = Nsis', '----------',
  'Path = $INSTDIR\endfieldime.dll', 'Path = $INSTDIR\endfieldimex64.dll', 'Path = $INSTDIR\endfieldimeARM.dll',
  'Path = $INSTDIR\endfieldimeARM64.dll', 'Path = $INSTDIR\endfieldimeARM64X.dll',
  'Path = $INSTDIR\WeaselSetup.exe', 'Path = $INSTDIR\EndfieldIMEServer.exe', 'Path = $INSTDIR\WeaselDeployer.exe',
  'Path = $INSTDIR\WeaselLanguageProfile.ps1', 'Path = $INSTDIR\rime.dll', 'Path = $INSTDIR\WinSparkle.dll',
  'Path = $INSTDIR\WinSparkle-COPYING.txt',
  'Path = $INSTDIR\rime-install.bat', 'Path = $INSTDIR/data/weasel.yaml', 'Path = $INSTDIR/data/essay.txt',
  'Path = $INSTDIR/data/opencc/TSCharacters.ocd2'
)
Assert-InstallerListing $validListing
Assert-Rejected { Assert-InstallerListing ($validListing -replace 'Type = Nsis', 'Type = 7z') } 'not an NSIS installer'
foreach ($missing in @('endfieldimeARM64X.dll', 'EndfieldIMEServer.exe', 'WinSparkle-COPYING.txt', 'WeaselLanguageProfile.ps1', 'TSCharacters.ocd2')) {
  $incomplete = @($validListing | Where-Object { -not $_.EndsWith($missing) })
  Assert-Rejected { Assert-InstallerListing $incomplete } 'The installer is missing'
}
Write-Host 'Release script tests passed (version validation and NSIS payload validation).'