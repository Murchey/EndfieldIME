param([string]$OutDir = "C:\b\endfield-zip-tests")
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$root = (Resolve-Path "$PSScriptRoot\..\..").Path
if (Test-Path $OutDir) { Remove-Item -Recurse -Force $OutDir }
New-Item -ItemType Directory -Force $OutDir | Out-Null

$schemaTemplate = @'
schema:
  schema_id: __ID__
  name: 压缩包测试方案
  version: "1.0"
  author:
    - EndfieldIME test

engine:
  translators:
    - table_translator

translator:
  dictionary: __ID__
  prism: __ID__

'@

$dictTemplate = @'
# Rime dictionary
---
name: __ID__
version: "1.0"
sort: by_weight
...

你	ni	1
好	hao	1

'@

function New-SchemaPackage([string]$dir, [string]$schemaId, [string]$wrap) {
  $base = if ($wrap) { Join-Path $dir $wrap } else { $dir }
  New-Item -ItemType Directory -Force (Join-Path $base "cn_dicts") | Out-Null
  New-Item -ItemType Directory -Force (Join-Path $base "lua") | Out-Null
  $schema = $schemaTemplate.Replace("__ID__", $schemaId)
  $dict = $dictTemplate.Replace("__ID__", $schemaId)
  $extra = $dictTemplate.Replace("__ID__", ($schemaId + "_extra"))
  $utf8 = New-Object Text.UTF8Encoding($false)
  [IO.File]::WriteAllText((Join-Path $base ($schemaId + ".schema.yaml")), $schema, $utf8)
  [IO.File]::WriteAllText((Join-Path $base ($schemaId + ".dict.yaml")), $dict, $utf8)
  [IO.File]::WriteAllText((Join-Path $base "cn_dicts\extra.dict.yaml"), $extra, $utf8)
  [IO.File]::WriteAllText((Join-Path $base "lua\endfield_test.lua"), "local M = {}`nreturn M`n", $utf8)
  [IO.File]::WriteAllText((Join-Path $base "README.md"), "# packaged`n", $utf8)
  [IO.File]::WriteAllText((Join-Path $base "setup.exe"), "MZ", $utf8)
}

function New-Zip([string]$source, [string]$zip) {
  if (Test-Path $zip) { Remove-Item -Force $zip }
  [IO.Compression.ZipFile]::CreateFromDirectory($source, $zip, [IO.Compression.CompressionLevel]::Optimal, $false)
}

$flat = Join-Path $OutDir "flat"
New-Item -ItemType Directory -Force $flat | Out-Null
New-SchemaPackage $flat "endfield_zip_flat" ""
New-Zip $flat (Join-Path $OutDir "flat.zip")

$wrapped = Join-Path $OutDir "wrapped"
New-Item -ItemType Directory -Force $wrapped | Out-Null
New-SchemaPackage $wrapped "endfield_zip_wrapped" "rimedemo"
New-Zip $wrapped (Join-Path $OutDir "wrapped.zip")

$nested = Join-Path $OutDir "nested"
New-Item -ItemType Directory -Force $nested | Out-Null
New-SchemaPackage $nested "endfield_zip_nested" "endfield-nested"
New-Zip $nested (Join-Path $OutDir "nested.zip")

$evil = Join-Path $OutDir "evil"
New-Item -ItemType Directory -Force $evil | Out-Null
New-SchemaPackage $evil "endfield_zip_evil" ""
$evilZip = Join-Path $OutDir "evil.zip"
New-Zip $evil $evilZip
$archive = [IO.Compression.ZipFile]::Open($evilZip, [IO.Compression.ZipArchiveMode]::Update)
$traversal = $archive.CreateEntry("..\..\endfield-escaped.txt")
$writer = New-Object IO.StreamWriter($traversal.Open())
$writer.Write("escaped")
$writer.Dispose()
$archive.Dispose()

$utf8 = New-Object Text.UTF8Encoding($false)
[IO.File]::WriteAllText((Join-Path $OutDir "broken.zip"), "not a zip file", $utf8)

$empty = Join-Path $OutDir "emptypkg"
New-Item -ItemType Directory -Force $empty | Out-Null
[IO.File]::WriteAllText((Join-Path $empty "readme.txt"), "nothing here", $utf8)
New-Zip $empty (Join-Path $OutDir "noschema.zip")

# 7. Legacy package whose member names are GBK bytes without the UTF-8 flag.
#    Chinese Windows packers wrote these for years, and a UTF-8 ANSI system
#    has no CP_ACP to fall back on, so the reader needs its own GBK guess.
$gbk = [Text.Encoding]::GetEncoding(936)
$gbkEntries = @(
  @{ Name = "endfield_zip_gbk.schema.yaml"; Text = $schemaTemplate.Replace("__ID__", "endfield_zip_gbk") },
  @{ Name = "endfield_zip_gbk.dict.yaml"; Text = $dictTemplate.Replace("__ID__", "endfield_zip_gbk") },
  @{ Name = "中文目录/说明.txt"; Text = "测试" }
)
$gbkZip = Join-Path $OutDir "gbk.zip"
if (Test-Path $gbkZip) { Remove-Item -Force $gbkZip }
$stream = [IO.File]::Create($gbkZip)
$writer = New-Object IO.BinaryWriter($stream)
$centralStream = New-Object IO.MemoryStream
$centralWriter = New-Object IO.BinaryWriter($centralStream)
$crcTable = New-Object "uint32[]" 256
for ($n = 0; $n -lt 256; $n++) {
  $c = [uint32]$n
  for ($k = 0; $k -lt 8; $k++) {
    if ($c -band 1) { $c = [uint32](0xEDB88320 -bxor ($c -shr 1)) } else { $c = [uint32]($c -shr 1) }
  }
  $crcTable[$n] = $c
}
function Get-Crc([byte[]]$data) {
  $crc = [uint32]::MaxValue
  foreach ($byte in $data) {
    $crc = $crcTable[([uint32]($crc -bxor $byte)) -band 0xFF] -bxor ($crc -shr 8)
  }
  return [uint32]($crc -bxor [uint32]::MaxValue)
}
foreach ($item in $gbkEntries) {
  $nameBytes = $gbk.GetBytes($item.Name)
  $payload = $utf8.GetBytes($item.Text)
  $crc = Get-Crc $payload
  $offset = $stream.Position
  # Local header: flags 0 means "name is not UTF-8", which is the point.
  $writer.Write([uint32]0x04034b50); $writer.Write([uint16]20); $writer.Write([uint16]0)
  $writer.Write([uint16]0); $writer.Write([uint16]0); $writer.Write([uint16]0)
  $writer.Write($crc); $writer.Write([uint32]$payload.Length); $writer.Write([uint32]$payload.Length)
  $writer.Write([uint16]$nameBytes.Length); $writer.Write([uint16]0)
  $writer.Write($nameBytes); $writer.Write($payload)
  $centralWriter.Write([uint32]0x02014b50); $centralWriter.Write([uint16]20); $centralWriter.Write([uint16]20)
  $centralWriter.Write([uint16]0); $centralWriter.Write([uint16]0); $centralWriter.Write([uint16]0)
  $centralWriter.Write([uint16]0); $centralWriter.Write($crc)
  $centralWriter.Write([uint32]$payload.Length); $centralWriter.Write([uint32]$payload.Length)
  $centralWriter.Write([uint16]$nameBytes.Length); $centralWriter.Write([uint16]0)
  $centralWriter.Write([uint16]0); $centralWriter.Write([uint16]0); $centralWriter.Write([uint16]0)
  $centralWriter.Write([uint32]0); $centralWriter.Write([uint32]$offset)
  $centralWriter.Write($nameBytes)
}
$centralOffset = $stream.Position
$central = $centralStream.ToArray()
$writer.Write($central)
$writer.Write([uint32]0x06054b50); $writer.Write([uint16]0); $writer.Write([uint16]0)
$writer.Write([uint16]$gbkEntries.Count); $writer.Write([uint16]$gbkEntries.Count)
$writer.Write([uint32]$central.Length); $writer.Write([uint32]$centralOffset)
$writer.Write([uint16]0)
$writer.Flush()
$writer.Dispose()
$stream.Dispose()

Get-ChildItem $OutDir -Filter *.zip | Select-Object Name, Length | Format-Table -AutoSize
Write-Host "fixtures: $OutDir"