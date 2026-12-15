param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release'
)
$ErrorActionPreference = 'Stop'
# Builds the archive players install: it extracts into the Crysis root folder.
# It carries no game files; the mod builds its co-op levels from the player's
# own copy of the game on first start.
$repoRoot = Split-Path $PSScriptRoot
$buildDir = Join-Path $repoRoot "build\x64-$Configuration"
$package = Join-Path $buildDir 'package\CrysisCoop'
foreach ($file in @('Bin64\CrysisCoop.dll', 'Bin64\CrysisCoopLevels.exe', 'Game\Libs\UI\FrontEnd\MultiPlayer.gfx', 'Game\Libs\UI\HUD_CoopDowned.gfx', 'info.xml')) {
    if (-not (Test-Path -LiteralPath (Join-Path $package $file))) { throw "Build the mod first (scripts\build.ps1): $file" }
}
if (Get-ChildItem -LiteralPath $package -Recurse -Filter *.pak) { throw 'The package must not contain level files.' }
# The levels tool moves every other file out of the player's Mods\CrysisCoop\Game.
$modFiles = @(& (Join-Path $package 'Bin64\CrysisCoopLevels.exe') --list-mod-files)
$gameFolder = Join-Path $package 'Game'
foreach ($file in Get-ChildItem -LiteralPath $gameFolder -Recurse -File) {
    $relative = $file.FullName.Substring($gameFolder.Length + 1)
    if ($modFiles -notcontains $relative) { throw "Add Game\$relative to ModFiles in Code/Levels/CoopLevels.cpp." }
}
[xml]$info = Get-Content -LiteralPath (Join-Path $package 'info.xml') -Raw
$version = $info.Mod.version
$readme = Join-Path $repoRoot 'Mod\Dist\README.txt'
$distDir = Join-Path $buildDir 'dist'
$staging = Join-Path $distDir 'staging'
if (Test-Path -LiteralPath $staging) { Remove-Item -LiteralPath $staging -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $staging 'Mods') -Force | Out-Null
Copy-Item -LiteralPath $package -Destination (Join-Path $staging 'Mods') -Recurse
Copy-Item -LiteralPath $readme -Destination (Join-Path $staging 'Mods\CrysisCoop\README.txt')
Copy-Item -LiteralPath (Join-Path $repoRoot 'Mod\Dist\PlayCrysisCoop.cmd') -Destination $staging

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = Join-Path $distDir "CrysisCoop-$version.zip"
if (Test-Path -LiteralPath $archive) { Remove-Item -LiteralPath $archive }
# Entries are named with forward slashes, which Windows PowerShell 5.1 does not do by itself.
$zip = [IO.Compression.ZipFile]::Open($archive, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($file in Get-ChildItem -LiteralPath $staging -Recurse -File) {
        $name = $file.FullName.Substring($staging.Length + 1).Replace('\', '/')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $file.FullName, $name, [IO.Compression.CompressionLevel]::Optimal)
    }
} finally { $zip.Dispose() }
Remove-Item -LiteralPath $staging -Recurse -Force

$archiveSha256 = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Output "Archive: $archive ($([math]::Round((Get-Item -LiteralPath $archive).Length / 1MB, 1)) MB, sha256=$archiveSha256)"
