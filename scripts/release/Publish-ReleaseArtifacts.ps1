function Publish-ReleaseArtifacts {
  [CmdletBinding()]
  param(
    [Parameter(Mandatory = $true)][string]$DistRoot,
    [Parameter(Mandatory = $true)][string]$ArtifactVersion,
    [Parameter(Mandatory = $true)][ValidateSet('msbuild', 'xmake')][string]$Builder,
    [Parameter(Mandatory = $true)][string]$InstallerSource,
    [Parameter(Mandatory = $true)][string]$SymbolsSource
  )

  foreach ($file in @($InstallerSource, $SymbolsSource)) {
    $item = Get-Item -LiteralPath $file -ErrorAction Stop
    if ($item.PSIsContainer -or $item.Length -eq 0) {
      throw "Cannot publish missing or empty release input: $file"
    }
  }

  $destination = Join-Path $DistRoot $ArtifactVersion
  $suffix = if ($Builder -eq 'msbuild') { '' } else { '-xmake' }
  $installerName = "EndfieldIME-$ArtifactVersion$suffix-windows-installer.exe"
  $symbolsName = "EndfieldIME-$ArtifactVersion$suffix-symbols.7z"
  $checksumName = if ($Builder -eq 'msbuild') { 'SHA256SUMS.txt' } else { 'SHA256SUMS-xmake.txt' }
  $installer = Join-Path $destination $installerName
  $symbols = Join-Path $destination $symbolsName
  $checksumsPath = Join-Path $destination $checksumName

  New-Item -ItemType Directory -Force -Path $DistRoot | Out-Null
  $token = [guid]::NewGuid().ToString('N')
  $staging = Join-Path $DistRoot ('.publish-' + $token)
  $backup = Join-Path $DistRoot ('.backup-' + $token)
  New-Item -ItemType Directory -Path $staging | Out-Null
  $destinationMoved = $false
  try {
    if (Test-Path -LiteralPath $destination -PathType Container) {
      Get-ChildItem -LiteralPath $destination -Force |
        Copy-Item -Destination $staging -Recurse -Force
    }
    Copy-Item -LiteralPath $InstallerSource -Destination (Join-Path $staging $installerName) -Force
    Copy-Item -LiteralPath $SymbolsSource -Destination (Join-Path $staging $symbolsName) -Force

    $checksums = foreach ($name in @($installerName, $symbolsName)) {
      $file = Join-Path $staging $name
      $hash = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()
      '{0}  {1}' -f $hash, $name
    }
    # LF line endings keep this file compatible with GNU sha256sum.
    [IO.File]::WriteAllText((Join-Path $staging $checksumName), (($checksums -join "`n") + "`n"), [Text.Encoding]::ASCII)

    if (Test-Path -LiteralPath $destination -PathType Container) {
      [IO.Directory]::Move($destination, $backup)
      $destinationMoved = $true
    }
    try {
      [IO.Directory]::Move($staging, $destination)
    } catch {
      if ($destinationMoved) {
        [IO.Directory]::Move($backup, $destination)
        $destinationMoved = $false
      }
      throw
    }
    if ($destinationMoved) {
      Remove-Item -LiteralPath $backup -Recurse -Force
      $destinationMoved = $false
    }
  } finally {
    if (Test-Path -LiteralPath $staging -PathType Container) {
      Remove-Item -LiteralPath $staging -Recurse -Force
    }
    if ($destinationMoved -and (Test-Path -LiteralPath $backup -PathType Container) -and
        -not (Test-Path -LiteralPath $destination)) {
      [IO.Directory]::Move($backup, $destination)
    }
  }

  [pscustomobject]@{
    Destination = $destination
    InstallerPath = $installer
    SymbolsPath = $symbols
    ChecksumPath = $checksumsPath
  }
}
