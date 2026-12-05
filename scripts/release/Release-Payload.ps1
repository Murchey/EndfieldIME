function Assert-InstallerListing {
  param([string[]]$Listing)

  if ($Listing -notcontains 'Type = Nsis') { throw 'The release file is not an NSIS installer.' }

  # 7-Zip reports expanded NSIS paths such as $INSTDIR\data\weasel.yaml.
  $paths = @($Listing | ForEach-Object {
    if ($_ -match '^Path = (.+)$') { $Matches[1].Replace('/', '\') }
  })
  foreach ($payload in @('endfieldime.dll', 'endfieldimex64.dll', 'endfieldimeARM.dll', 'endfieldimeARM64.dll', 'endfieldimeARM64X.dll',
      'WeaselSetup.exe', 'EndfieldIMEServer.exe', 'WeaselDeployer.exe', 'WeaselLanguageProfile.ps1',
      'rime.dll', 'WinSparkle.dll', 'WinSparkle-COPYING.txt', 'Saira-OFL.txt', 'rime-install.bat', 'weasel.yaml', 'essay.txt', 'TSCharacters.ocd*')) {
    if (-not ($paths | Where-Object { ($_ -split '\\')[-1] -like $payload })) {
      throw "The installer is missing '$payload'."
    }
  }
}