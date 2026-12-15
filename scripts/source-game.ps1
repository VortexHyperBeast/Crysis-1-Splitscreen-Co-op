# Dot-sourced by scripts that read the source installation. Order: $env:CRYSIS_SOURCE_GAME,
# the root prepare-runtime.ps1 recorded, the classic retail path.
function Get-CrysisSourceGame([string]$RepoRoot) {
    if ($env:CRYSIS_SOURCE_GAME) { return $env:CRYSIS_SOURCE_GAME }
    $info = Join-Path $RepoRoot 'runtime\game\source-installation.json'
    if (Test-Path -LiteralPath $info) {
        $root = (Get-Content -LiteralPath $info -Raw | ConvertFrom-Json).SourceGameRoot
        if ($root -and (Test-Path -LiteralPath (Join-Path $root 'Game'))) { return $root }
    }
    return 'C:\Program Files (x86)\Electronic Arts\Crytek\Crysis'
}
