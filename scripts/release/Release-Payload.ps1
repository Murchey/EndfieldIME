function Assert-InstallerListing {
  param([string[]]$Listing, [string[]]$BundledPaths = @())

  if ($Listing -notcontains 'Type = Nsis') { throw 'The release file is not an NSIS installer.' }

  # 7-Zip reports expanded NSIS paths such as $INSTDIR\data\weasel.yaml.
  $paths = @($Listing | ForEach-Object {
    if ($_ -match '^Path = (.+)$') { $Matches[1].Replace('/', '\') }
  })
  foreach ($payload in @('endfieldime.dll', 'endfieldimex64.dll', 'endfieldimeARM.dll', 'endfieldimeARM64.dll', 'endfieldimeARM64X.dll',
      'WeaselSetup.exe', 'EndfieldIMEServer.exe', 'WeaselDeployer.exe', 'WeaselLanguageProfile.ps1',
      'rime.dll', 'WinSparkle.dll', 'WinSparkle-COPYING.txt', 'Saira-OFL.txt', 'rime-install.bat', 'weasel.yaml', 'default.yaml', 'bundle.sha256', 'PROVENANCE.md', 'TSCharacters.ocd*')) {
    if (-not ($paths | Where-Object { ($_ -split '\\')[-1] -like $payload })) {
      throw "The installer is missing '$payload'."
    }
  }
  $dataPaths = @($paths | ForEach-Object {
    $relative = $_ -replace '^\$INSTDIR\\', ''
    if ($relative.StartsWith('data\')) { $relative.Substring('data\'.Length) }
  })
  foreach ($id in @('rime_ice', 'double_pinyin', 'double_pinyin_abc', 'double_pinyin_flypy', 'double_pinyin_jiajia', 'double_pinyin_mspy', 'double_pinyin_sogou', 'double_pinyin_ziguang', 'wubi86_jidian')) {
    if ($dataPaths -notcontains "$id.schema.yaml") { throw "The installer is missing schema $id." }
  }
  if ($BundledPaths.Count -and (Compare-Object -ReferenceObject $BundledPaths -DifferenceObject $dataPaths)) {
    throw "The installer data tree does not match the staged bundle."
  }
}
