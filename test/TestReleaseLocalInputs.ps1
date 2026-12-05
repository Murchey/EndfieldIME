$ErrorActionPreference = 'Stop'

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$BuildScript = Join-Path $RepoRoot 'scripts/release/Build-Release.ps1'
$BatchScript = Join-Path $RepoRoot 'build_release.bat'

function Assert-True([bool]$Condition, [string]$Message) {
  if (-not $Condition) { throw "ASSERT: $Message" }
}

function Assert-Equal($Expected, $Actual, [string]$Message) {
  if ("$Expected" -cne "$Actual") {
    throw "ASSERT: $Message (expected '$Expected', got '$Actual')"
  }
}

function Get-Ast([string]$Path) {
  $tokens = $null
  $errors = $null
  $ast = [System.Management.Automation.Language.Parser]::ParseFile($Path, [ref]$tokens, [ref]$errors)
  if ($errors.Count -gt 0) { throw "Parse error in ${Path}: $($errors[0].Message)" }
  return $ast
}

$ast = Get-Ast $BuildScript
$assignments = @($ast.FindAll({
  param($node) $node -is [System.Management.Automation.Language.AssignmentStatementAst]
}, $true))

$preparedAst = $assignments | Where-Object { $_.Left.Extent.Text -eq '$preparedInputs' } | Select-Object -First 1
$reuseAst = $assignments | Where-Object { $_.Left.Extent.Text -eq '$reuseLocalInputs' } | Select-Object -First 1
Assert-True ($null -ne $preparedAst) 'Missing $preparedInputs assignment.'
Assert-True ($null -ne $reuseAst) 'Missing $reuseLocalInputs assignment.'

$preparedPaths = @($preparedAst.Right.FindAll({
  param($node) $node -is [System.Management.Automation.Language.StringConstantExpressionAst]
}, $true) | ForEach-Object { $_.Value })
Assert-True ($preparedPaths.Count -ge 8) "Expected at least 8 prepared inputs, got $($preparedPaths.Count)."
Assert-Equal $preparedPaths.Count @($preparedPaths | Sort-Object -Unique).Count 'Prepared inputs must be unique.'

$reuseText = $reuseAst.Right.Extent.Text
Assert-True ($reuseText -match '\$preparedInputs') 'Reuse expression must read $preparedInputs.'
Assert-True ($reuseText -match 'Test-Path') 'Reuse expression must test input existence.'
Assert-True ($reuseText -match 'Get-ChildItem') 'Reuse expression must inspect the OpenCC data.'
Assert-True ($reuseText -match '\$env:BOOST_ROOT') 'Reuse expression must read BOOST_ROOT.'

$allowedCommands = @('Test-Path', 'Get-ChildItem', 'Where-Object', 'Join-Path')
$commands = @($reuseAst.Right.FindAll({
  param($node) $node -is [System.Management.Automation.Language.CommandAst]
}, $true) | ForEach-Object { $_.GetCommandName() })
foreach ($command in $commands) {
  Assert-True ($allowedCommands -contains $command) "Unexpected command '$command' in reuse expression."
}

$ifAst = $ast.FindAll({
  param($node)
  $node -is [System.Management.Automation.Language.IfStatementAst] -and
    $node.Clauses.Count -eq 1 -and
    $node.Clauses[0].Item1.Extent.Text.Trim() -eq '$reuseLocalInputs'
}, $true) | Select-Object -First 1
Assert-True ($null -ne $ifAst) 'Missing the if ($reuseLocalInputs) block.'
Assert-True ($ifAst.Clauses[0].Item2.Extent.Text -match '\$Prepared\s*=\s*\$true') 'The reuse block must set $Prepared = $true.'

$testRoot = Join-Path ([System.IO.Path]::GetTempPath()) ('endfield-release-local-inputs-' + [guid]::NewGuid().ToString('N'))
$boostRoot = Join-Path $testRoot 'deps/boost_1_84_0'
$boostVersion = Join-Path $boostRoot 'boost/version.hpp'

$harnessTemplate = @'
param([bool]$SourceValue, [bool]$PrebuiltWinSparkleValue)
$Source = $SourceValue
$PrebuiltWinSparkle = $PrebuiltWinSparkleValue
$preparedInputs = __PREPARED__
$reuseLocalInputs = __REUSE__
$Prepared = $false
__IFBLOCK__
[pscustomobject]@{
  Reuse = [bool]$reuseLocalInputs
  Count = @($preparedInputs).Count
  Prepared = [bool]$Prepared
}
'@

$harnessText = $harnessTemplate.Replace('__PREPARED__', $preparedAst.Right.Extent.Text)
$harnessText = $harnessText.Replace('__REUSE__', $reuseText)
$harnessText = $harnessText.Replace('__IFBLOCK__', $ifAst.Extent.Text)
$harness = [ScriptBlock]::Create($harnessText)

function Invoke-Harness([bool]$Source, [bool]$PrebuiltWinSparkle) {
  & $harness -SourceValue $Source -PrebuiltWinSparkleValue $PrebuiltWinSparkle 6>$null
}

function New-FixtureFile([string]$Root, [string]$RelativePath) {
  $path = Join-Path $Root $RelativePath
  New-Item -ItemType Directory -Force -Path (Split-Path -Parent $path) | Out-Null
  [System.IO.File]::WriteAllText($path, "test fixture: $RelativePath" + [Environment]::NewLine)
}

$previousBoostRoot = $env:BOOST_ROOT
try {
  New-Item -ItemType Directory -Force -Path $testRoot | Out-Null
  foreach ($relativePath in $preparedPaths) { New-FixtureFile $testRoot $relativePath }
  New-FixtureFile $boostRoot 'boost/version.hpp'
  New-FixtureFile $testRoot 'output/data/opencc/TSCharacters.ocd2'
  $env:BOOST_ROOT = $boostRoot
  Push-Location $testRoot

  try {
    $testCases = @(
      @{ Name = 'Reuse: all prepared inputs present'; Body = {
          $result = Invoke-Harness $false $false
          Assert-Equal $true $result.Reuse 'Complete inputs must enable reuse.'
          Assert-Equal $true $result.Prepared 'Complete inputs must mark $Prepared.'
          Assert-Equal $preparedPaths.Count $result.Count 'All prepared inputs must be assigned.'
        } },
      @{ Name = 'Reuse: any missing prepared input disables reuse'; Body = {
          foreach ($relativePath in $preparedPaths) {
            $path = Join-Path $testRoot $relativePath
            $backup = [System.IO.File]::ReadAllText($path)
            try {
              Remove-Item -LiteralPath $path -Force
              $result = Invoke-Harness $false $false
              Assert-Equal $false $result.Reuse "Missing '$relativePath' must disable reuse."
              Assert-Equal $false $result.Prepared "Missing '$relativePath' must not mark $Prepared."
            } finally {
              [System.IO.File]::WriteAllText($path, $backup)
            }
          }
        } },
      @{ Name = 'Reuse: Source forces a rebuild'; Body = {
          $result = Invoke-Harness $true $false
          Assert-Equal $false $result.Reuse 'Source must disable reuse.'
          Assert-Equal $false $result.Prepared 'Source must not mark $Prepared.'
        } },
      @{ Name = 'Reuse: PrebuiltWinSparkle forces a rebuild'; Body = {
          $result = Invoke-Harness $false $true
          Assert-Equal $false $result.Reuse 'PrebuiltWinSparkle must disable reuse.'
        } },
      @{ Name = 'Reuse: missing Boost version disables reuse'; Body = {
          Remove-Item -LiteralPath $boostVersion -Force
          try {
            $result = Invoke-Harness $false $false
            Assert-Equal $false $result.Reuse 'Missing boost/version.hpp must disable reuse.'
          } finally {
            [System.IO.File]::WriteAllText($boostVersion, 'test fixture: boost/version.hpp')
          }
        } },
      @{ Name = 'Reuse: missing OpenCC data disables reuse'; Body = {
          $openccFile = Join-Path $testRoot 'output/data/opencc/TSCharacters.ocd2'
          Remove-Item -LiteralPath $openccFile -Force
          try {
            $result = Invoke-Harness $false $false
            Assert-Equal $false $result.Reuse 'Missing OpenCC data must disable reuse.'
          } finally {
            [System.IO.File]::WriteAllText($openccFile, 'test fixture: TSCharacters.ocd2')
          }
        } },
      @{ Name = 'Batch: build_release.bat loads env.bat'; Body = {
          $lines = @([System.IO.File]::ReadAllText($BatchScript) -split '\r?\n')
          $envLine = -1
          $buildLine = -1
          for ($index = 0; $index -lt $lines.Count; $index++) {
            if ($lines[$index] -match '(?i)^\s*if\s+exist\s+"%~dp0env\.bat"\s+call\s+"%~dp0env\.bat"') { $envLine = $index }
            if ($lines[$index] -match '(?i)powershell\.exe.*Build-Release\.ps1') { $buildLine = $index }
          }
          Assert-True ($envLine -ge 0) 'build_release.bat must load env.bat.'
          Assert-True ($buildLine -gt $envLine) 'env.bat must load before Build-Release.ps1.'
        } }
    )

    $failures = New-Object System.Collections.ArrayList
    foreach ($testCase in $testCases) {
      try {
        & $testCase.Body
        Write-Host "PASS $($testCase.Name)"
      } catch {
        [void]$failures.Add("$($testCase.Name): $($_.Exception.Message)")
        Write-Host "FAIL $($testCase.Name): $($_.Exception.Message)" -ForegroundColor Red
      }
    }

    if ($failures.Count -gt 0) {
      Write-Host "$($failures.Count) release local-inputs test case(s) failed:" -ForegroundColor Red
      foreach ($failure in $failures) { Write-Host "  $failure" -ForegroundColor Red }
      exit 1
    }
    Write-Host "Release local-inputs tests passed ($($testCases.Count) cases)."
  } finally {
    Pop-Location
  }
} finally {
  $env:BOOST_ROOT = $previousBoostRoot
  if (Test-Path -LiteralPath $testRoot) {
    Remove-Item -LiteralPath $testRoot -Recurse -Force
  }
}
