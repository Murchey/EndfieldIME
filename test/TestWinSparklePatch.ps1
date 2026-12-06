$ErrorActionPreference = 'Stop'

# Guards the pinned WinSparkle source patch. The patch must keep LF line
# endings because the pinned upstream src/ui.cpp is LF; a CRLF patch no
# longer matches the context lines and git apply fails at src/ui.cpp:1034.
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$PatchPath = Join-Path $RepoRoot 'bundled_winsparkle.patch'
$PinnedVersion = '0.9.2'
$PinnedCommit = '9f43e81c1dfcdacd4e8f24a2503d332870ae6ab8'
$PreimageBlob = 'd401acaf31bd2379166d18fa7f532f249d105933'
$PostimageBlob = '61d58f45f0b7d4ef1456b6710936c57fd1cb56c1'

function Assert-True([bool]$Condition, [string]$Message) {
  if (-not $Condition) { throw "ASSERT: $Message" }
}

function Invoke-Git([string]$Directory, [string[]]$Arguments) {
  Push-Location -LiteralPath $Directory
  $previousPreference = $ErrorActionPreference
  try {
    # git prints expected diagnostics (for example a failed --check) to
    # stderr. Capture them as data instead of letting Stop turn them into a
    # terminating NativeCommandError before the exit code can be inspected.
    $ErrorActionPreference = 'Continue'
    $output = @(& git.exe @Arguments 2>&1)
    $exitCode = $LASTEXITCODE
  } finally {
    $ErrorActionPreference = $previousPreference
    Pop-Location
  }
  return [pscustomobject]@{ ExitCode = $exitCode; Output = $output }
}

function Format-GitFailure([object]$Result) {
  return (@($Result.Output) -join [Environment]::NewLine)
}

function Get-BlobHash([string]$Directory, [string]$RelativePath) {
  $result = Invoke-Git $Directory @('hash-object', '--no-filters', $RelativePath)
  $text = @($result.Output) -join [Environment]::NewLine
  Assert-True ($result.ExitCode -eq 0) "git hash-object failed for '$RelativePath': $text"
  $hash = @($result.Output | Where-Object { "$_" -match '^[0-9a-f]{40}$' } | Select-Object -Last 1)
  Assert-True ($hash.Count -eq 1) "git hash-object printed no blob hash for '$RelativePath': $text"
  return [string]$hash[0]
}

# Always disable autocrlf so the test checks the bytes CI uses whether it
# runs on a Windows developer machine or on the Linux/Windows CI runner.
function Invoke-Apply([string]$Directory, [string]$PatchFile, [string[]]$Options = @()) {
  $arguments = @('-c', 'core.autocrlf=false', 'apply') + @($Options) + @($PatchFile)
  return Invoke-Git $Directory $arguments
}

$bytes = [IO.File]::ReadAllBytes($PatchPath)
$crCount = @($bytes | Where-Object { $_ -eq 13 }).Count
Assert-True ($crCount -eq 0) "bundled_winsparkle.patch contains $crCount CR byte(s). The pinned upstream src/ui.cpp is LF-only, so the patch must also use LF line endings."

$patchText = [IO.File]::ReadAllText($PatchPath)
Assert-True ($patchText.EndsWith([string][char]10)) 'bundled_winsparkle.patch must end with a newline.'
$patchLines = @($patchText -split "\n")
Assert-True ($patchLines[0] -ceq 'diff --git a/src/ui.cpp b/src/ui.cpp') "Unexpected patch header: $($patchLines[0])"
Assert-True ($patchText.Contains('@@ -1034,6 +1034,7 @@')) 'The first hunk must still start at upstream src/ui.cpp:1034.'
Assert-True ($patchText.Contains('@@ -1043,6 +1044,7 @@')) 'The second hunk must still start at upstream src/ui.cpp:1043.'
Assert-True ($patchText.Contains('+        /*')) 'The patch must still open the comment before the webview navigation handler.'
Assert-True ($patchText.Contains('+        */')) 'The patch must still close the comment after the webview navigation handler.'

# The prepare script names the source cache after the patch hash. Prefer that
# directory but accept any cached tree whose HEAD is still the pinned commit,
# which keeps the test useful when an older cache was restored.
$patchHash = (Get-FileHash -LiteralPath $PatchPath -Algorithm SHA256).Hash
$expectedSource = Join-Path $RepoRoot "deps/winsparkle-$PinnedVersion-$patchHash/source"
$candidates = @()
if (Test-Path -LiteralPath $expectedSource -PathType Container) { $candidates += $expectedSource }
$depsDirectory = Join-Path $RepoRoot 'deps'
if (Test-Path -LiteralPath $depsDirectory -PathType Container) {
  foreach ($directory in @(Get-ChildItem -LiteralPath $depsDirectory -Directory -Filter 'winsparkle-*')) {
    $candidate = Join-Path $directory.FullName 'source'
    if (-not ($candidates -contains $candidate)) { $candidates += $candidate }
  }
}
$sourceDir = $null
foreach ($candidate in $candidates) {
  if (-not (Test-Path -LiteralPath (Join-Path $candidate 'src/ui.cpp') -PathType Leaf)) { continue }
  $head = Invoke-Git $candidate @('rev-parse', 'HEAD')
  if ($head.ExitCode -ne 0) { continue }
  if (((@($head.Output) -join '') -replace '\s', '') -ceq $PinnedCommit) { $sourceDir = $candidate; break }
}
Assert-True ($null -ne $sourceDir) "No WinSparkle source cache at the pinned commit $PinnedCommit was found under deps. Run scripts/release/Prepare-WinSparkle.ps1 -Source first."

$workRoot = Join-Path ([IO.Path]::GetTempPath()) ('endfield-winsparkle-patch-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path (Join-Path $workRoot 'src') | Out-Null
try {
  Copy-Item -LiteralPath (Join-Path $sourceDir 'src/ui.cpp') -Destination (Join-Path $workRoot 'src/ui.cpp')
  Copy-Item -LiteralPath $PatchPath -Destination (Join-Path $workRoot 'bundled_winsparkle.patch')

  # A source cache prepared by a previous run already contains the patch.
  # Restore the preimage there first so the forward check always runs against
  # the exact pinned upstream content.
  $reverseCheck = Invoke-Apply $workRoot 'bundled_winsparkle.patch' @('--reverse', '--check')
  if ($reverseCheck.ExitCode -eq 0) {
    $reverse = Invoke-Apply $workRoot 'bundled_winsparkle.patch' @('--reverse')
    Assert-True ($reverse.ExitCode -eq 0) ("The cached source is patched but git apply --reverse failed: " + (Format-GitFailure $reverse))
  }

  $preimageHash = Get-BlobHash $workRoot 'src/ui.cpp'
  Assert-True ($preimageHash -ceq $PreimageBlob) "Cached src/ui.cpp is not the pinned upstream content (blob $preimageHash, expected $PreimageBlob). The source cache is dirty."

  $forwardCheck = Invoke-Apply $workRoot 'bundled_winsparkle.patch' @('--check')
  Assert-True ($forwardCheck.ExitCode -eq 0) ("git apply --check rejected bundled_winsparkle.patch: " + (Format-GitFailure $forwardCheck))

  $forward = Invoke-Apply $workRoot 'bundled_winsparkle.patch'
  Assert-True ($forward.ExitCode -eq 0) ("git apply failed for bundled_winsparkle.patch: " + (Format-GitFailure $forward))
  $postimageHash = Get-BlobHash $workRoot 'src/ui.cpp'
  Assert-True ($postimageHash -ceq $PostimageBlob) "Patched src/ui.cpp does not have the expected content (blob $postimageHash, expected $PostimageBlob)."

  $reverseCheck = Invoke-Apply $workRoot 'bundled_winsparkle.patch' @('--reverse', '--check')
  Assert-True ($reverseCheck.ExitCode -eq 0) ("git apply --reverse --check rejected the patched tree: " + (Format-GitFailure $reverseCheck))
  $reverse = Invoke-Apply $workRoot 'bundled_winsparkle.patch' @('--reverse')
  Assert-True ($reverse.ExitCode -eq 0) ("git apply --reverse failed: " + (Format-GitFailure $reverse))
  $restoredHash = Get-BlobHash $workRoot 'src/ui.cpp'
  Assert-True ($restoredHash -ceq $PreimageBlob) "Reversing the patch did not restore the pinned upstream content (blob $restoredHash, expected $PreimageBlob)."

  # Regression guard: a CRLF copy of the same patch must be rejected, which
  # proves this test catches the historical CI failure mode.
  $crlfPath = Join-Path $workRoot 'crlf.patch'
  [IO.File]::WriteAllBytes($crlfPath, [Text.Encoding]::UTF8.GetBytes($patchText.Replace([string][char]10, ([string][char]13 + [string][char]10))))
  $crlfCheck = Invoke-Apply $workRoot 'crlf.patch' @('--check')
  Assert-True ($crlfCheck.ExitCode -ne 0) 'A CRLF copy of the patch unexpectedly applies, so the line-ending guard is ineffective.'
} finally {
  Remove-Item -LiteralPath $workRoot -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host 'WinSparkle patch tests passed.'
# The final regression check intentionally expects git apply --check to fail
# for CRLF, leaving LASTEXITCODE nonzero. GitHub's Windows PowerShell shell
# propagates that native exit code unless the script clears it explicitly.
$global:LASTEXITCODE = 0
