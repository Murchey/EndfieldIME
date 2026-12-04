[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$version = '0.9.2'
$commit = '9f43e81c1dfcdacd4e8f24a2503d332870ae6ab8'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$patch = Join-Path $repo 'bundled_winsparkle.patch'
$patchHash = (Get-FileHash -LiteralPath $patch -Algorithm SHA256).Hash
$cache = Join-Path $repo "deps/winsparkle-$version-$patchHash"
$files = @{
  'x64/Release/WinSparkle.dll' = 'output/WinSparkle.dll'
  'x64/Release/WinSparkle.lib' = 'lib64/WinSparkle.lib'
  'Release/WinSparkle.dll' = 'output/Win32/WinSparkle.dll'
  'Release/WinSparkle.lib' = 'lib/WinSparkle.lib'
  'COPYING' = 'output/WinSparkle-COPYING.txt'
}

function Invoke-Checked([string]$File, [string[]]$Arguments) {
  & $File @Arguments
  if ($LASTEXITCODE -ne 0) { throw "$File exited with code $LASTEXITCODE." }
}

if (-not (Test-Path -LiteralPath (Join-Path $cache 'build.ok') -PathType Leaf)) {
  foreach ($command in @('git.exe', 'nuget.exe', 'msbuild.exe')) {
    if (-not (Get-Command $command -ErrorAction SilentlyContinue)) {
      throw "$command is required to build pinned WinSparkle. Use a VS developer shell with NuGet CLI."
    }
  }
  $temp = Join-Path ([IO.Path]::GetTempPath()) ('endfieldime-winsparkle-' + [guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory -Path $temp | Out-Null
  try {
    $source = Join-Path $temp 'source'
    Invoke-Checked 'git.exe' @('-c', 'core.autocrlf=false', 'clone', '--branch', "v$version", '--depth', '1', 'https://github.com/vslavik/winsparkle.git', $source)
    $resolved = & git.exe -C $source rev-parse HEAD
    if ($LASTEXITCODE -ne 0 -or $resolved -ne $commit) { throw "WinSparkle v$version resolved to '$resolved'; expected $commit." }
    $license = Join-Path $source 'COPYING'
    $licenseBlob = & git.exe -C $source hash-object $license
    if ($LASTEXITCODE -ne 0 -or $licenseBlob -ne '2095b43d4d8eb7ac855044af4cac5017070d6e4a') {
      throw 'WinSparkle COPYING is missing or does not match the pinned source.'
    }
    Push-Location -LiteralPath $source
    try {
      Invoke-Checked 'git.exe' @('submodule', 'update', '--init', '--recursive')
      $sourcePatch = Join-Path $source 'bundled_winsparkle.patch'
      Copy-Item -LiteralPath $patch -Destination $sourcePatch
      Invoke-Checked 'git.exe' @('apply', '--check', 'bundled_winsparkle.patch')
      Invoke-Checked 'git.exe' @('apply', 'bundled_winsparkle.patch')
      Invoke-Checked 'nuget.exe' @('restore', 'WinSparkle.sln', '-NonInteractive')
      foreach ($platform in @('x64', 'Win32')) {
        Invoke-Checked 'msbuild.exe' @('-m', '-t:Build', '-p:Configuration=Release', "-p:Platform=$platform", 'WinSparkle.sln')
      }
    } finally { Pop-Location }
    foreach ($relativePath in $files.Keys) {
      $file = Get-Item -LiteralPath (Join-Path $source $relativePath)
      if ($file.PSIsContainer -or $file.Length -eq 0) { throw "Invalid WinSparkle output: $relativePath" }
      $target = Join-Path $cache $relativePath
      New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
      Copy-Item -LiteralPath $file.FullName -Destination $target -Force
    }
    Set-Content -LiteralPath (Join-Path $cache 'build.ok') -Value $commit -Encoding Ascii
  } finally {
    # Only remove the unique temp directory created above.
    if ((Resolve-Path -LiteralPath $temp).Path -eq $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
  }
}

$licenseBlob = & git.exe -C $repo hash-object (Join-Path $cache 'COPYING')
if ($LASTEXITCODE -ne 0 -or $licenseBlob -ne '2095b43d4d8eb7ac855044af4cac5017070d6e4a') {
  throw "Invalid cached WinSparkle license. Remove the dedicated cache directory and retry: $cache"
}
foreach ($relativePath in $files.Keys) {
  $file = Get-Item -LiteralPath (Join-Path $cache $relativePath)
  if ($file.PSIsContainer -or $file.Length -eq 0) { throw "Invalid cached WinSparkle output: $relativePath" }
  Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $repo $files[$relativePath]) -Force
}
Write-Host "Prepared pinned WinSparkle $version ($commit) and its COPYING license."
