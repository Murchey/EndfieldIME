[CmdletBinding()]
param(
  [string]$Destination,
  [string]$Source
)
$ErrorActionPreference = 'Stop'

# CI ran this script in a Windows PowerShell host that could not resolve
# Get-FileHash. Compute SHA-256 through the .NET API so staging does not depend
# on module auto-loading in the caller's environment.
function Get-Sha256Hex([string]$Path) {
  $sha = [System.Security.Cryptography.SHA256]::Create()
  try {
    $stream = [System.IO.File]::OpenRead($Path)
    try {
      return ([System.BitConverter]::ToString($sha.ComputeHash($stream))).Replace('-', '').ToLowerInvariant()
    } finally {
      $stream.Dispose()
    }
  } finally {
    $sha.Dispose()
  }
}
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
if (-not $Source) { $Source = Join-Path $repo 'schemas/data' }
if (-not $Destination) { $Destination = Join-Path $repo 'output/bundled-data' }
$Source = (Resolve-Path -LiteralPath $Source).Path
$Destination = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
if ($Destination.TrimEnd('\') -eq $Source.TrimEnd('\') -or
    $Source.StartsWith($Destination.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
  throw 'The staging destination must not contain the source schemas.'
}
$manifestPath = Join-Path (Split-Path $Source) 'SHA256SUMS'
$manifestFiles = @()
foreach ($line in [IO.File]::ReadAllLines($manifestPath)) {
  if ($line -notmatch '^([0-9a-fA-F]{64}) [ *](data/.+)$') { throw "Invalid source checksum entry: $line" }
  $expected = $Matches[1]
  $relative = $Matches[2].Substring('data/'.Length)
  $manifestFiles += $relative.Replace('/', '\')
  $file = Join-Path $Source $relative
  if ((Get-Sha256Hex $file) -ne $expected) {
    throw "Bundled source checksum mismatch: $relative"
  }
}
$sourceFiles = @(Get-ChildItem -LiteralPath $Source -Recurse -File | ForEach-Object {
  $_.FullName.Substring($Source.Length + 1)
})
if (Compare-Object -ReferenceObject $manifestFiles -DifferenceObject $sourceFiles) {
  throw 'The source schema tree differs from its pinned manifest.'
}
$parent = Split-Path $Destination
New-Item -ItemType Directory -Force -Path $parent | Out-Null
$stage = Join-Path $parent ('.schema-stage-' + [guid]::NewGuid().ToString('N'))
$backup = Join-Path $parent ('.schema-backup-' + [guid]::NewGuid().ToString('N'))
$published = $false
try {
  New-Item -ItemType Directory -Path $stage | Out-Null
  Get-ChildItem -LiteralPath $Source -Force | Copy-Item -Destination $stage -Recurse -Force
  Copy-Item -LiteralPath (Join-Path $repo 'output/data/weasel.yaml') -Destination $stage
  $opencc = Join-Path $stage 'opencc'
  New-Item -ItemType Directory -Path $opencc -Force | Out-Null
  # Rime's generic OpenCC dictionaries support the bundled conversion switches.
  $conversionRoot = Join-Path $repo 'output/data/opencc'
  if (-not (Test-Path -LiteralPath $conversionRoot)) {
    throw 'Missing runtime OpenCC conversion data. Run build.bat opencc first.'
  }
  foreach ($file in Get-ChildItem -LiteralPath $conversionRoot -File) {
    $target = Join-Path $opencc $file.Name
    if (-not (Test-Path -LiteralPath $target)) { Copy-Item -LiteralPath $file.FullName -Destination $target }
  }
  $bundle = Get-Content -LiteralPath (Join-Path (Split-Path $Source) 'bundle.json') -Raw | ConvertFrom-Json
  $required = @($bundle.required_data_paths | ForEach-Object { $_.Substring('data/'.Length) })
  $required += @($bundle.selectable_schemas | ForEach-Object { $_.file.Substring('data/'.Length) })
  $required += @('weasel.yaml', 'opencc/s2t.json', 'opencc/s2hk.json')
  foreach ($file in $required) {
    if (-not (Test-Path -LiteralPath (Join-Path $stage $file))) { throw "Missing bundled schema input: $file" }
  }
  $manifest = @(Get-ChildItem -LiteralPath $stage -Recurse -File | Sort-Object FullName | ForEach-Object {
    $relative = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
    '{0}  {1}' -f (Get-Sha256Hex $_.FullName), $relative
  })
  [IO.File]::WriteAllLines((Join-Path $stage 'bundle.sha256'), $manifest, [Text.Encoding]::ASCII)
  if (Test-Path -LiteralPath $Destination) { [IO.Directory]::Move($Destination, $backup) }
  try { [IO.Directory]::Move($stage, $Destination); $published = $true }
  catch { if (Test-Path -LiteralPath $backup) { [IO.Directory]::Move($backup, $Destination) }; throw }
  Write-Output "Bundled desktop schemas staged to $Destination"
} finally {
  foreach ($temporary in @($stage, $backup)) {
    if (Test-Path -LiteralPath $temporary) {
      if ($temporary -eq $backup -and -not $published) { continue }
      Remove-Item -LiteralPath $temporary -Force -Recurse
    }
  }
}
