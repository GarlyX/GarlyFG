# GarlyFG release package (Phase 20): Release build + ctest, then a zip with the application, the tools
# and the documentation.
#
#   powershell -ExecutionPolicy Bypass -File scripts\package.ps1 [-SkipTests]
#
# Output: dist\GarlyFG-<version>-win64.zip
param([switch]$SkipTests)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root "build-release"

$verLine = Select-String -Path (Join-Path $root "include\garlyfg\garlyfg.hpp") -Pattern 'GARLYFG_VERSION_STRING "([^"]+)"'
$version = $verLine.Matches[0].Groups[1].Value

cmake -S $root -B $build -A x64 | Out-Host
cmake --build $build --config Release --parallel | Out-Host
if (-not $SkipTests) {
    ctest --test-dir $build -C Release --output-on-failure | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "testler başarısız, paket oluşturulmadı" }
}

$stage = Join-Path $root "dist\GarlyFG-$version-win64"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force (Join-Path $stage "tools") | Out-Null
$bin = Join-Path $build "bin\Release"
Copy-Item (Join-Path $bin "garlyfg.exe") $stage
Copy-Item (Join-Path $bin "garlyfg-cli.exe") $stage
Get-ChildItem $bin -Filter "fg_*.exe" | Copy-Item -Destination (Join-Path $stage "tools")
foreach ($doc in "README.md", "CHANGELOG.md", "LICENSE") {
    $p = Join-Path $root $doc
    if (Test-Path $p) { Copy-Item $p $stage }
}
# User guide and the detailed documentation (docs\kilavuz.md is the entry point).
$docs = Join-Path $root "docs"
if (Test-Path $docs) { Copy-Item $docs (Join-Path $stage "docs") -Recurse }
$zip = "$stage.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path "$stage\*" -DestinationPath $zip
Write-Host "Paket: $zip"
# Contents of the archive (verification).
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::OpenRead($zip)
try { $archive.Entries | ForEach-Object { Write-Host ("  {0,10:N0}  {1}" -f $_.Length, $_.FullName) } } finally { $archive.Dispose() }
