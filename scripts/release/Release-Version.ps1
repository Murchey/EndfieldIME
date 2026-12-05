function Normalize-ManualReleaseTag {
  param([AllowEmptyString()][string]$Tag)

  $normalized = $Tag.Trim()
  if ($normalized.StartsWith('V', [System.StringComparison]::Ordinal)) {
    $normalized = 'v' + $normalized.Substring(1)
  }
  return $normalized
}

function Get-ReleaseVersion {
  param([AllowEmptyString()][string]$Tag)

  if (-not $Tag) {
    $versionFile = Join-Path $PSScriptRoot '../../VERSION'
    $Tag = (Get-Content -LiteralPath $versionFile -Raw -ErrorAction Stop).Trim()
    if ($Tag -cnotmatch '\A[0-9]+\.[0-9]+\.[0-9]+\z') {
      throw "VERSION must contain a plain numeric X.Y.Z version."
    }
  }
  if ($Tag.Length -gt 64 -or $Tag -cnotmatch '\A(?:v)?(?<version>(?:0|[1-9][0-9]{0,4})\.(?:0|[1-9][0-9]{0,4})\.(?:0|[1-9][0-9]{0,4}))(?<suffix>-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?\z') {
    throw "Invalid release tag '$Tag'. Use vX.Y.Z or vX.Y.Z-suffix."
  }
  $version = $Matches.version
  $prerelease = [bool]$Matches.suffix
  foreach ($component in $version.Split('.')) {
    if ([int]$component -gt 65535) { throw 'Windows version components cannot exceed 65535.' }
  }
  [pscustomobject]@{ Version = $version; Build = 0; ArtifactVersion = $Tag; Prerelease = $prerelease }
}