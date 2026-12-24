# Verifies the .zip scheme package import end to end against the native
# verification host. The host must be built first:
#   $env:BOOST_ROOT="C:\b"; cmd /c test\UI-verification\build-settings.cmd
# Every archive is generated locally, so the test needs no network access.
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File test\UI-verification\test-import-zip.ps1
#   pwsh -File test/UI-verification/test-import-zip.ps1 -Fixtures C:\b\my-fixtures
param([string]$Fixtures = "")

$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$out = Join-Path $root "test/UI-verification/out/settings"
$exe = Join-Path $out "settings_preview.exe"
$shared = Join-Path $root "output/bundled-data"

if (-not (Test-Path $exe)) { throw "missing $exe; build it with test\UI-verification\build-settings.cmd" }
if (-not (Test-Path $shared)) { throw "missing $shared; run scripts/release/Stage-BundledSchemas.ps1" }
if (-not (Test-Path (Join-Path $out "rime.dll"))) { throw "missing rime.dll next to $exe" }

if (-not $Fixtures) { $Fixtures = Join-Path "C:\b" "endfield-zip-fixtures" }
$Fixtures = [IO.Path]::GetFullPath($Fixtures)

# The fixtures generator writes beside itself; keep the tree out of the repo.
$generator = Join-Path $PSScriptRoot "make-import-zip-fixtures.ps1"
& $generator -OutDir $Fixtures
foreach ($name in @("flat.zip", "wrapped.zip", "nested.zip", "evil.zip", "broken.zip", "noschema.zip", "gbk.zip")) {
  if (-not (Test-Path (Join-Path $Fixtures $name))) { throw "fixture generation failed: $name missing" }
}

$run = Join-Path $out "zip-import-run"
if (Test-Path $run) { Remove-Item -Recurse -Force $run }
New-Item -ItemType Directory -Force $run | Out-Null
$failures = New-Object System.Collections.Generic.List[string]

Push-Location $out
try {
  # The host resolves rime.dll from its own directory, so every case runs here.
  function Invoke-Import([string]$mode, [string]$path, [string]$profile, [string]$expected) {
    $arguments = @($shared, $profile, $mode, $path)
    if ($expected) { $arguments += $expected }
    $stdout = Join-Path $run "stdout.txt"
    $stderr = Join-Path $run "stderr.txt"
    $process = Start-Process -FilePath $exe -ArgumentList $arguments -Wait -PassThru `
      -NoNewWindow -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    $text = @()
    if (Test-Path $stdout) { $text += Get-Content $stdout -Raw }
    if (Test-Path $stderr) { $text += Get-Content $stderr -Raw }
    return @{ Exit = $process.ExitCode; Output = ($text -join "`n") }
  }

  function Assert-Imported([string]$label, [string]$zip, [string]$name, [string[]]$expected, [string[]]$forbidden) {
    $profile = Join-Path $run $name
    $result = Invoke-Import "--import-zip" $zip $profile $name
    if ($result.Exit -ne 0) { $failures.Add("${label}: exit=$($result.Exit) $($result.Output)"); return }
    if ($result.Output -notmatch "EXPECTED-SCHEMA-SELECTED $name") { $failures.Add("${label}: schema $name not selectable"); return }
    foreach ($file in $expected) {
      if (-not (Test-Path (Join-Path $profile $file))) { $failures.Add("${label}: missing $file") }
    }
    foreach ($file in $forbidden) {
      if (Test-Path (Join-Path $profile $file)) { $failures.Add("${label}: imported $file") }
    }
    Write-Host "PASS $label"
  }

  Assert-Imported "flat package imports and its schema is selectable" `
    (Join-Path $Fixtures "flat.zip") "endfield_zip_flat" `
    @("endfield_zip_flat.schema.yaml", "endfield_zip_flat.dict.yaml",
      "cn_dicts\extra.dict.yaml", "lua\endfield_test.lua") `
    @("README.md", "setup.exe")

  Assert-Imported "single top-level folder is unwrapped" `
    (Join-Path $Fixtures "wrapped.zip") "endfield_zip_wrapped" `
    @("endfield_zip_wrapped.schema.yaml", "cn_dicts\extra.dict.yaml") @()

  Assert-Imported "wrapping folder name may differ from the schema id" `
    (Join-Path $Fixtures "nested.zip") "endfield_zip_nested" `
    @("endfield_zip_nested.schema.yaml") @()

  # Legacy packers wrote GBK member names without the UTF-8 flag; the reader
  # has to decode them instead of mangling dictionary directory names.
  $gbkProfile = Join-Path $run "gbk"
  $gbk = Invoke-Import "--import-zip" (Join-Path $Fixtures "gbk.zip") $gbkProfile "endfield_zip_gbk"
  if ($gbk.Exit -ne 0) {
    $failures.Add("gbk names: exit=$($gbk.Exit) $($gbk.Output)")
  } elseif (-not (Test-Path (Join-Path $gbkProfile "中文目录\说明.txt"))) {
    $failures.Add("gbk names: Chinese member path was not decoded")
  } else {
    Write-Host "PASS GBK member names are decoded"
  }

  # A traversal member must never escape the profile or the host directory.
  $evilProfile = Join-Path $run "evil"
  $evil = Invoke-Import "--import-zip" (Join-Path $Fixtures "evil.zip") $evilProfile "endfield_zip_evil"
  $leaked = @(
    (Join-Path $Fixtures "endfield-escaped.txt"),
    (Join-Path (Split-Path $Fixtures) "endfield-escaped.txt"),
    (Join-Path $run "endfield-escaped.txt"),
    (Join-Path $out "endfield-escaped.txt"),
    (Join-Path $evilProfile "..\..\endfield-escaped.txt")
  ) | Where-Object { Test-Path $_ }
  if ($leaked) {
    $failures.Add("traversal: wrote $($leaked -join ', ')")
  } elseif ($evil.Exit -ne 0) {
    if ($evil.Output -notmatch "IMPORT-FAILED") { $failures.Add("traversal: unexpected error $($evil.Output)") }
    else { Write-Host "PASS traversal member refused instead of escaping" }
  } else {
    Write-Host "PASS traversal member dropped, package still imported"
  }

  $broken = Invoke-Import "--import-zip" (Join-Path $Fixtures "broken.zip") (Join-Path $run "broken")
  if ($broken.Exit -eq 20 -and $broken.Output -match "IMPORT-FAILED") {
    Write-Host "PASS a non-archive is rejected with a message"
  } else {
    $failures.Add("broken: expected a reported failure, got exit=$($broken.Exit) $($broken.Output)")
  }

  $noschema = Invoke-Import "--import-zip" (Join-Path $Fixtures "noschema.zip") (Join-Path $run "noschema")
  if ($noschema.Exit -eq 20 -and $noschema.Output -match "schema.yaml") {
    Write-Host "PASS an archive without a schema is rejected with a message"
  } else {
    $failures.Add("noschema: expected a reported failure, got exit=$($noschema.Exit) $($noschema.Output)")
  }

  $folder = Invoke-Import "--import-folder" (Join-Path $Fixtures "flat") (Join-Path $run "asfolder")
  if ($folder.Exit -ne 0) { $failures.Add("folder import: exit=$($folder.Exit) $($folder.Output)") }
  else { Write-Host "PASS folder import keeps working" }

  $staging = Get-ChildItem $run -Directory -Recurse -Filter "endfield-package-*" -ErrorAction SilentlyContinue
  if ($staging) { $failures.Add("staging directory leaked: $($staging.FullName -join ', ')") }
  else { Write-Host "PASS no extraction staging directory is left behind" }
} finally {
  Remove-Item (Join-Path $run "stdout.txt"), (Join-Path $run "stderr.txt") -Force -ErrorAction SilentlyContinue
  Pop-Location
}

if ($failures.Count) {
  Write-Host ""
  $failures | ForEach-Object { Write-Host "FAIL $_" }
  exit 1
}
Write-Host ""
Write-Host "ALL ZIP IMPORT CHECKS PASSED"
exit 0