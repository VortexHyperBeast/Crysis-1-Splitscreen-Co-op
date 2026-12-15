param([string]$SourceGameRoot)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
if (-not $SourceGameRoot) { . (Join-Path $PSScriptRoot 'source-game.ps1'); $SourceGameRoot = Get-CrysisSourceGame $repoRoot }
$SourceGameRoot = (Resolve-Path -LiteralPath $SourceGameRoot).Path
$runtimeGame = Join-Path $repoRoot 'runtime\game'
$runtimeBin = Join-Path $runtimeGame 'Bin64'
$sourceAssets = Join-Path $SourceGameRoot 'Game'
if (-not (Test-Path -LiteralPath $sourceAssets -PathType Container)) { throw 'Source game assets were not found.' }
$sourceLauncher = (Get-Item -LiteralPath (Join-Path $SourceGameRoot 'Bin64\Crysis.exe')).VersionInfo
if ($sourceLauncher.ProductName -ne 'C1-Launcher' -or $sourceLauncher.FileVersion -ne 'v8 64-bit') {
    throw 'The source installation must have C1-Launcher v8 x64.'
}
$engine = (Get-Item -LiteralPath (Join-Path $SourceGameRoot 'Bin64\CrySystem.dll')).VersionInfo
if ($engine.FileMajorPart -ne 1 -or $engine.FileMinorPart -ne 1 -or $engine.FileBuildPart -ne 1 -or $engine.FilePrivatePart -ne 6156) {
    throw 'This mod currently targets Crysis 1.2.1 (build 6156).'
}
if (@(Get-Process -Name Crysis,CrysisDedicatedServer,CrysisHeadlessServer,EditorLauncher,Editor -ErrorAction SilentlyContinue).Count) {
    throw 'Close running game/server/editor processes before preparing the runtime.'
}
foreach ($folder in @($runtimeGame, $runtimeBin)) {
    if ((Test-Path -LiteralPath $folder) -and ((Get-Item -LiteralPath $folder).Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected directory link: $folder"
    }
}
$assetLink = Join-Path $runtimeGame 'Game'
$existingLink = Get-Item -LiteralPath $assetLink -Force -ErrorAction SilentlyContinue
# The installation moved: drop the dead link (only the link; its target is gone).
# Test-Path is false for a dead junction, so it is looked up with Get-Item.
if ($existingLink -and $existingLink.LinkType -eq 'Junction' -and -not (Test-Path -LiteralPath $existingLink.Target)) {
    [System.IO.Directory]::Delete($assetLink)
    $existingLink = $null
}
if ($existingLink) {
    if ($existingLink.LinkType -ne 'Junction' -or [System.IO.Path]::GetFullPath($existingLink.Target) -ne $sourceAssets) {
        throw 'The runtime Game directory is not the expected asset junction.'
    }
}
New-Item -ItemType Directory -Path $runtimeBin -Force | Out-Null
$binaryCopies = @(Get-ChildItem -LiteralPath (Join-Path $SourceGameRoot 'Bin64') -File | ForEach-Object {
    $target = Join-Path $runtimeBin $_.Name
    Copy-Item -LiteralPath $_.FullName -Destination $target -Force
    $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
    if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $hash) { throw "Runtime copy verification failed: $target" }
    [pscustomobject]@{ Name = $_.Name; SHA256 = $hash }
})
if (-not (Test-Path -LiteralPath $assetLink)) {
    New-Item -ItemType Junction -Path $assetLink -Target $sourceAssets | Out-Null
}
[pscustomobject]@{
    SourceGameRoot = $SourceGameRoot
    RuntimeGameRoot = $runtimeGame
    AssetDirectory = $sourceAssets
    PreparedUTC = [DateTime]::UtcNow.ToString('o')
    Binaries = $binaryCopies
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $runtimeGame 'source-installation.json') -Encoding utf8
Write-Output "Development runtime ready: $runtimeGame"
