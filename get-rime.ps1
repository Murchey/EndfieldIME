param (
  [switch]$h, [string]$help, [string]$proxy, [string]$tag, [string]$os, [string]$build_variant, [boolean]$extract, [string]$use
)
if ($h -or $help -eq "--help") {
  $msg = "
  get-rime.ps1

    a Powershell script to get rime lib files

  -h                             show help message
  --help                         show help message
  -proxy [string]                default no proxy, format like http://yourdomain:port
  -tag [string]                  default the latest public release, or tag_name like 1.11.2 or latest(for nightly build)
  -os [string]                   default your running system if it's not set, Windows or macOS optional
  -build_variant [string]        default msvc for Windows, universal for macOS. clang and mingw are optional for Windows too
  -extract [boolean]             default false, 7z in PATH is required
  -use [string]                  dev is for building weasel, weasel is for common usage in weasel(update rime.dll)

  All these params are optional.
  To use some kind of mirror of github, set it up in ~/.git-rime.conf.ps1
  just like example bellow:

  # -----------------------------------------------------------------------------
  # for github mirror
  # get-rime api url
  `$global:api_pat = 'https://api.github.com/repos/rime/librime/releases/'

  # modify download url with -replace in get-rime.ps1, every download link
  `$global:url_pat = 'github'
  `$global:url_replace = 'github'

  # proxy setting, should be set in ~/.get-rime.conf.ps1
  #`$global:proxy_ = 'http://127.0.0.1:8008'

  # only for handling rate limit issue
  # if `$api_pat is not original, don't touch this for security
  #`$global:authorization = '<your token>'
  # -----------------------------------------------------------------------------
  "
  Write-Host $msg
  exit
}
function SafeExit {
  param ([int]$Code = 0)
  function SafeDelVars {
    param ( $vars)
    $vars | ForEach-Object {
      try {
        Get-Variable -Name $_ -ErrorAction Stop > $null
        Remove-Variable -Name $_ -Scope Global
      } catch { }
    }
  }
  SafeDelVars @("authorization", "proxy_", "api_pat", "url_pat", "url_replace")
  exit $Code
}
# set $os if $os not provide
if (!$os) {
  if ([System.Runtime.InteropServices.RuntimeInformation]::IsOSPlatform([System.Runtime.InteropServices.OSPlatform]::Windows)) {
    $os = "Windows"
  } elseif ([System.Runtime.InteropServices.RuntimeInformation]::IsOSPlatform([System.Runtime.InteropServices.OSPlatform]::OSX)) {
    $os = "macOS"
  }
}
# eixt if $os is not Windows or macOS
if (($os -ne "Windows") -and ($os -ne "macOS")) {
  Write-Host "OS $os not supported, Windows or macOS is required."
  SafeExit
}
# set patterns
# Releases use a version number; older releases and nightlies use a commit hash.
$revision_pattern = '(?:[0-9]+\.[0-9]+\.[0-9]+|[0-9a-fA-F]+)'
if ($os -eq "Windows") {
  if (!$build_variant -or ($build_variant -eq "msvc")) {
    $build_variant = "msvc"
    $pattern = ""
    if ($use -eq "weasel") {
      $pattern = "rime-" + $revision_pattern + "-" + $os + "-" + $build_variant + "-x(64|86)\.7z"
    } else {
      $pattern = "rime-(deps-)?" + $revision_pattern + "-" + $os + "-" + $build_variant + "-x(64|86)\.7z"
    }
  } elseif ($build_variant -eq "mingw") {
    $pattern = "rime-" + $revision_pattern + "-" + $os + "-" + $build_variant + "\.tar.bz2"
  } elseif ($build_variant -eq "clang") {
    $pattern = "rime-(deps-)?" + $revision_pattern + "-" + $os + "-" + $build_variant + "-x64\.7z"
  }
  $home_dir = $env:UserProfile
} else {
  $build_variant = "universal"
  $pattern = "rime-(deps-)?" + $revision_pattern + "-" + $os + "-" + $build_variant + "\.tar.bz2"
  $home_dir = $HOME
}
if ($PSBoundParameters.ContainsKey("use") -and ($use -eq "weasel" -or $use -eq "dev")) {
  $extract = $true
}
# -Parallel require Powershell 7.0 or greater, default try to use it
$parallel = ($PSVersionTable.PSVersion.Major -ge 7)
# proxy credential
# $username = "your_proxy_username"
# $password = ConvertTo-SecureString "your_proxy_password" -AsPlainText -Force
# $proxyCredential = New-Object System.Management.Automation.PSCredential($username, $password)

# set GitHub API URL
$global:api_pat = "https://api.github.com/repos/rime/librime/releases/"
$global:url_pat = "github"
$global:url_replace = "github"
# if ~/.get-rime.conf.ps1 exist, source it
if (Test-Path "$home_dir/.get-rime.conf.ps1") { & "$home_dir/.get-rime.conf.ps1" }
# if $api_pat not set, use the original api url, in case of conf files not exist
if (!$api_pat) { $api_pat = "https://api.github.com/repos/rime/librime/releases/" }
if ($env:ENDFIELD_GITHUB_PROXY) {
  $proxyBase = $env:ENDFIELD_GITHUB_PROXY.TrimEnd('/')
  $global:api_pat = "$proxyBase/https://api.github.com/repos/rime/librime/releases/"
  $global:url_pat = 'github'
  $global:url_replace = ($proxyBase -replace '^https?://','') + '/https://github'
}
if ($tag) {
  $apiUrl = $api_pat + "tags/$tag"
} else {
  $apiUrl = $api_pat + "latest"
}
$webRequestParams = @{
  Uri = $apiUrl
  Headers = @{ Accept = "application/vnd.github.v3+json" }
}
if (($api_pat -match "^https://api.github.com.*$") -and $authorization) {
  $webRequestParams.Headers.Authorization = "token $authorization"
} elseif ($authorization) {
  Write-Host "⛔ Caution:
  $api_pat is not original api url
  authorization should be removed or commented for security"
  SafeExit
}

if (!$proxy -and $proxy_) {
  $proxy = $proxy_
}
if ($proxy) {
  $webRequestParams.Proxy = $proxy
  $webRequestParams.ProxyCredential = $proxyCredential
}
# try request response
try {
  $response = Invoke-RestMethod @webRequestParams -ErrorAction Stop
} catch {
  Write-Host "❌ Error Invoke-RestMethod @webRequestParams: $($_.Exception.Message)"
  SafeExit 1
}
# check 64 bit
function Is64Bit {
  function IsWin11OrGreater {
    $osVersion = (Get-CimInstance Win32_OperatingSystem).Version
    # Windows 11 的版本号从 10.0.22000.0 开始
    if ([Version]$osVersion -ge [Version]"10.0.22000.0") {
        return $true
    } else {
        return $false
    }
  }
  $is64BitOs = [Environment]::Is64BitOperatingSystem
  $processorArchitecture = (Get-CimInstance Win32_Processor).Architecture
  switch ($processorArchitecture) {
      9 { $arch = "x64" }
      12 { $arch = "ARM64" }
      Default { $arch = "其他" }
  }
  if (IsWin11OrGreater) {
    if ($arch -eq "ARM64" -and $is64BitOs) { #ARM64
      return $true
    } elseif ($arch -eq "x64" -and $is64BitOs) {
      return $true
    } else {
      return $false
    }
  } else {
    if ($arch -eq "x64" -and $is64BitOs) {
      return $true
    } else {
      return $false
    }
  }
}
if ($os -eq "Windows" -and $use -eq "weasel") {
  $dllbit64 = Is64Bit
  if ($dllbit64) {
    $pattern = "rime-" + $revision_pattern + "-" + $os + "-" + $build_variant + "-x64\.7z"
  } else {
    $pattern = "rime-" + $revision_pattern + "-" + $os + "-" + $build_variant + "-x86\.7z"
  }
}
# Validate the selected assets before using any existing downloads or build outputs.
$assets = @($response.assets | Where-Object { $pattern -and $_.browser_download_url -match "/(?:$pattern)$" })
if (-not $assets.Count) {
  Write-Host "❌ Error: No matching assets found for $os $build_variant."
  SafeExit 1
}
if ($os -eq "Windows" -and $build_variant -eq "msvc" -and $use -eq "dev") {
  foreach ($architecture in @("x86", "x64")) {
    $runtimePattern = "/rime-" + $revision_pattern + "-Windows-msvc-" + $architecture + "\.7z$"
    if (-not ($assets | Where-Object { $_.browser_download_url -match $runtimePattern })) {
      Write-Host "❌ Error: Missing $architecture runtime asset required by -use dev."
      SafeExit 1
    }
  }
}
# Share the checked download between Windows PowerShell and parallel runspaces.
$download = {
  param ($asset, $requestOptions, $mirrorPattern, $mirrorReplacement, $downloadDir)
  $url = $asset.browser_download_url
  $fileName = [IO.Path]::GetFileName($url)
  $archive = Join-Path $downloadDir $fileName
  $partial = "$archive.$([guid]::NewGuid()).part"
  try {
    $existing = Get-Item -LiteralPath $archive -ErrorAction SilentlyContinue
    if ($existing -is [IO.FileInfo] -and $asset.size -gt 0 -and $existing.Length -eq $asset.size) {
      Write-Host "☑  $fileName is already in the current directory."
      return $fileName
    }
    if ($mirrorPattern -and $mirrorReplacement) {
      $url = $url -replace $mirrorPattern, $mirrorReplacement
    }
    Write-Host "⏳ Downloading $fileName..."
    Invoke-WebRequest @requestOptions -Uri $url -OutFile $partial | Out-Null
    $size = (Get-Item -LiteralPath $partial -ErrorAction Stop).Length
    if ($size -le 0 -or ($null -ne $asset.size -and $size -ne $asset.size)) {
      throw "Downloaded file size does not match the release asset."
    }
    if ($existing -and $existing.PSIsContainer) { throw "An output directory has the same name as the archive." }
    Move-Item -LiteralPath $partial -Destination $archive -Force -ErrorAction Stop
    Write-Host "☑  Downloaded $fileName to the current directory."
    return $fileName
  } catch {
    Write-Host "❌ Error downloading $($fileName): $($_.Exception.Message)"
  } finally {
    Remove-Item -LiteralPath $partial -Force -ErrorAction SilentlyContinue
  }
}
$downloadDir = (Get-Location).Path
$downloadOptions = @{ UseBasicParsing = $true; ErrorAction = 'Stop' }
if ($proxy) {
  $downloadOptions.Proxy = $proxy
  $downloadOptions.ProxyCredential = $webRequestParams.ProxyCredential
}
if ($parallel) {
  $downloadScript = $download.ToString()
  $fileNames = @($assets | ForEach-Object -Parallel {
    & ([scriptblock]::Create($using:downloadScript)) $_ $using:downloadOptions $using:url_pat $using:url_replace $using:downloadDir
  } -ThrottleLimit 4)
} else {
  $fileNames = @(foreach ($asset in $assets) {
    & $download $asset $downloadOptions $url_pat $url_replace $downloadDir
  })
}
if ($fileNames.Count -ne $assets.Count) {
  Write-Host "❌ Error: One or more release assets failed to download."
  SafeExit 1
}
if (-not $extract) { SafeExit }

$sevenZip = Get-Command 7z -ErrorAction SilentlyContinue
if (-not $sevenZip) {
  $sevenZipUrl = "https://github.com/ip7z/7zip/releases/download/24.08/7zr.exe"
  if ($url_pat -and $url_replace) { $sevenZipUrl = $sevenZipUrl -replace $url_pat, $url_replace }
  $sevenZip = Join-Path $downloadDir '7z.exe'
  $partial = "$sevenZip.$([guid]::NewGuid()).part"
  try {
    Write-Host "7z is not in PATH. Downloading 7z console tool from: $sevenZipUrl"
    Invoke-WebRequest @downloadOptions -Uri $sevenZipUrl -OutFile $partial | Out-Null
    if ((Get-Item -LiteralPath $partial -ErrorAction Stop).Length -le 0) { throw "Empty 7z download." }
    if (Test-Path -LiteralPath $sevenZip -PathType Container) { throw "$sevenZip is a directory." }
    Move-Item -LiteralPath $partial -Destination $sevenZip -Force -ErrorAction Stop
  } catch {
    Write-Host "❌ Error downloading 7z console tool: $($_.Exception.Message)"
    SafeExit 1
  } finally {
    Remove-Item -LiteralPath $partial -Force -ErrorAction SilentlyContinue
  }
}

function Expand-RimeArchive {
  param ([string]$Archive, [string]$Destination)
  & $sevenZip x -y "-o$Destination" $Archive > $null
  if ($LASTEXITCODE -ne 0) { throw "7z could not extract '$Archive' (exit $LASTEXITCODE)." }
}

# Extract into fresh staging so old output and .tar intermediates cannot mask failures.
$staging = Join-Path $downloadDir ('.get-rime-' + [guid]::NewGuid())
$extracted = @{}
try {
  New-Item -ItemType Directory -Path $staging -ErrorAction Stop > $null
  foreach ($fileName in $fileNames) {
    $outName = $fileName -replace '\.7z$|\.tar\.bz2$', '' -replace '^rime-deps-', 'rime-'
    $outPath = Join-Path $staging $outName
    $archive = Join-Path $downloadDir $fileName
    if ($fileName -match '\.tar\.bz2$') {
      Expand-RimeArchive $archive $staging
      $archive = Join-Path $staging ($fileName -replace '\.bz2$', '')
      if (-not (Test-Path -LiteralPath $archive -PathType Leaf)) { throw "Missing extracted tar: $archive" }
    }
    Expand-RimeArchive $archive $outPath
    if (-not (Test-Path -LiteralPath $outPath -PathType Container)) { throw "Missing extraction output for $fileName." }
    $extracted[$outName] = $outPath
    Write-Host "☑  Extracted $fileName to $outName"
  }

  if ($os -eq "Windows" -and $build_variant -eq "msvc" -and $use -in @("dev", "weasel")) {
    # Resolve copy sources only from runtime archives processed by this invocation.
    $dir86 = foreach ($fileName in $fileNames -match ('^rime-' + $revision_pattern + '-Windows-msvc-x86\.7z$')) {
      $extracted[([IO.Path]::GetFileNameWithoutExtension($fileName))]
    }
    $dir64 = foreach ($fileName in $fileNames -match ('^rime-' + $revision_pattern + '-Windows-msvc-x64\.7z$')) {
      $extracted[([IO.Path]::GetFileNameWithoutExtension($fileName))]
    }
    function MyCopyItem {
      param ([string]$src, [string]$subpath, [string]$dest)
      if (-not (Test-Path -Path $dest)) {
        New-Item -ItemType Directory -Path $dest -ErrorAction Stop > $null
      }
      if (Test-Path (Join-Path -Path $src -ChildPath $subpath)) {
        Copy-Item "$src\$subpath" $dest -ErrorAction Stop
        Write-Host "☑  $(Split-Path $src -Leaf)\$subpath has been copied to $dest"
      }
    }
    function KillEndfieldServer {
      $processName = "EndfieldIMEServer"
      $process = Get-Process $processName -ErrorAction SilentlyContinue
      while ($process) {
        if ($process) {
          Stop-Process -Name $processName -Force -ErrorAction SilentlyContinue
        }
        Start-Sleep -Seconds 0.5
        $process = Get-Process $processName -ErrorAction SilentlyContinue
        if (-not $process) {
          Write-Host "☑  $processName has been killed"
        }
      }
    }
    if ($use -eq "dev") {
      # Validate all required files before touching the previous build inputs.
      if (@($dir86).Count -ne 1 -or @($dir64).Count -ne 1) { throw "Expected one extracted runtime per architecture (x86 and x64)." }
      foreach ($required in @(
        (Join-Path $dir86 'dist/include/rime_api.h'),
        (Join-Path $dir86 'dist/lib/rime.lib'), (Join-Path $dir86 'dist/lib/rime.dll'),
        (Join-Path $dir64 'dist/lib/rime.lib'), (Join-Path $dir64 'dist/lib/rime.dll')
      )) {
        if (-not (Test-Path -LiteralPath $required -PathType Leaf)) { throw "Missing required extracted file: $required" }
      }
      if ((Test-Path ".\include") `
      -and (Test-Path ".\lib") -and (Test-Path ".\lib64") `
      -and (Test-Path ".\output\Win32")) {
        # Staging build inputs must not stop an installed upstream Weasel.
        Remove-Item include\rime_*.h -ErrorAction SilentlyContinue
        MyCopyItem -src $dir86 -subpath "dist\include\rime_*.h" -dest "include\"
        MyCopyItem -src $dir86 -subpath "dist\lib\rime.lib"     -dest "lib\"
        MyCopyItem -src $dir86 -subpath "dist\lib\rime.dll"     -dest "output\Win32\"
        MyCopyItem -src $dir86 -subpath "dist\lib\rime.pdb"     -dest "output\Win32\"
        MyCopyItem -src $dir64 -subpath "dist\lib\rime.lib"     -dest "lib64\"
        MyCopyItem -src $dir64 -subpath "dist\lib\rime.dll"     -dest "output\"
        MyCopyItem -src $dir64 -subpath "dist\lib\rime.pdb"     -dest "output\"
        MyCopyItem -src $dir64 -subpath "share\opencc\*.*"      -dest "output\data\opencc\"
      } else {
        throw "Current directory is not a weasel source directory."
      }
    } elseif ($use -eq "weasel") {
      $runtimeDir = if ($dllbit64) { $dir64 } else { $dir86 }
      if (@($runtimeDir).Count -ne 1 -or -not (Test-Path -LiteralPath (Join-Path $runtimeDir 'dist/lib/rime.dll') -PathType Leaf)) {
        throw "Missing required extracted rime.dll for the selected architecture."
      }
      if ([Environment]::Is64BitOperatingSystem) {
        $registryPath = "HKLM:\SOFTWARE\WOW6432Node\Murchey\EndfieldIME"
      } else {
        $registryPath = "HKLM:\SOFTWARE\Murchey\EndfieldIME"
      }
      try {
        $weaselRoot = (Get-ItemProperty -Path $registryPath -ErrorAction Stop).'WeaselRoot'
        $servercmd = Join-Path -Path $weaselRoot -ChildPath "EndfieldIMEServer.exe"
        KillEndfieldServer
        $processName = "EndfieldIMEServer"
        MyCopyItem -src $runtimeDir -subpath "dist\lib\rime.dll" -dest $weaselRoot
        MyCopyItem -src $runtimeDir -subpath "dist\lib\rime.pdb" -dest $weaselRoot
        Start-Process $servercmd -WorkingDirectory $weaselRoot
        if ($(Get-Process $processName -ErrorAction SilentlyContinue)) {
          Write-Host "☑  $processName has been started"
        }
      } catch [System.UnauthorizedAccessException] {
        Write-Host "❗ $_ please run as Administrator!"
        Start-Process $servercmd -WorkingDirectory $weaselRoot
        Write-Host "☑  $processName started"
        SafeExit
      } catch {
        Write-Host "❌ Error: $_"
      }
    }
  } else {
    foreach ($outName in $extracted.Keys) {
      $outPath = $extracted[$outName]
      $destination = Join-Path $downloadDir $outName
      if (Test-Path -LiteralPath $destination -PathType Container) {
        Get-ChildItem -LiteralPath $outPath -Force | Copy-Item -Destination $destination -Recurse -Force -ErrorAction Stop
      } else {
        Move-Item -LiteralPath $outPath -Destination $destination -ErrorAction Stop
      }
    }
  }
} catch {
  Write-Host "❌ Error extracting or staging release assets: $($_.Exception.Message)"
  SafeExit 1
} finally {
  Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue
}
SafeExit
