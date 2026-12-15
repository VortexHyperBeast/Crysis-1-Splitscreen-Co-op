param(
    [string]$GameRoot,
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [switch]$IfNeeded
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
if (-not $GameRoot) { $GameRoot = Join-Path $repoRoot 'runtime\game' }
$GameRoot = (Resolve-Path -LiteralPath $GameRoot).Path
$package = Join-Path $repoRoot "build\x64-$Configuration\package\CrysisCoop"
$modRoot = Join-Path $GameRoot 'Mods\CrysisCoop'
$runtime = Join-Path $repoRoot 'runtime'
$backupRoot = Join-Path $runtime ('install-backups\' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff'))
$relativePaths = @('Bin64\CrysisCoop.dll', 'Bin64\CrysisCoopLevels.exe', 'info.xml', 'LICENSE.txt', 'THIRD_PARTY.md', 'LICENSE-CryENGINE2-SDK.txt', 'LICENSE-pugixml.txt', 'LICENSE-miniz.txt','Game\Scripts\Entities\Triggers\AreaTrigger.lua', 'Game\Scripts\AI\Behaviors\Personalities\FollowerNPC\FollowerNPCIdle.lua', 'Game\Libs\UI\FrontEnd\MultiPlayer.gfx', 'Game\Libs\UI\HUD_CoopDowned.gfx')

foreach ($folder in @((Join-Path $GameRoot 'Mods'), $modRoot, (Join-Path $modRoot 'Bin64'))) {
    if ((Test-Path -LiteralPath $folder) -and ((Get-Item -LiteralPath $folder).Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
        throw "Refusing to install through a directory link: $folder"
    }
}
$launcher = (Get-Item -LiteralPath (Join-Path $GameRoot 'Bin64\Crysis.exe')).VersionInfo
if ($launcher.ProductName -ne 'C1-Launcher' -or $launcher.FileVersion -ne 'v8 64-bit') {
    throw 'This development setup expects C1-Launcher v8 x64.'
}
$dll = Get-Item -LiteralPath (Join-Path $package 'Bin64\CrysisCoop.dll')
if ($dll.VersionInfo.ProductName -ne 'CrysisCoop') { throw 'Unexpected mod DLL product name.' }
$bytes = [System.IO.File]::ReadAllBytes($dll.FullName)
$peOffset = [BitConverter]::ToInt32($bytes, 0x3c)
if ([BitConverter]::ToUInt16($bytes, $peOffset + 4) -ne 0x8664) { throw 'The mod DLL is not x64.' }
[xml]$info = Get-Content -LiteralPath (Join-Path $package 'info.xml') -Raw
if ($info.Mod.name -ne 'CrysisCoop') { throw 'Unexpected mod metadata.' }

# The levels tool moves every other file out of Mods\CrysisCoop\Game.
$modFiles = @(& (Join-Path $package 'Bin64\CrysisCoopLevels.exe') --list-mod-files)
foreach ($relative in $relativePaths -like 'Game\*') {
    if ($modFiles -notcontains $relative.Substring(5)) { throw "Add $relative to ModFiles in Code/Levels/CoopLevels.cpp." }
}

$plan = @(foreach ($relative in $relativePaths) {
    $source = Join-Path $package $relative
    $target = Join-Path $modRoot $relative
    if ((Test-Path -LiteralPath $target) -and ((Get-Item -LiteralPath $target).Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
        throw "Refusing to replace a file link: $target"
    }
    [pscustomobject]@{
        RelativePath = $relative
        Source = $source
        Target = $target
        SHA256 = (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
        PreviousSHA256 = if (Test-Path -LiteralPath $target) { (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash } else { $null }
        Backup = Join-Path $backupRoot $relative
    }
})
if ($IfNeeded -and -not @($plan | Where-Object { $_.SHA256 -ne $_.PreviousSHA256 }).Count) {
    Write-Output "CrysisCoop is up to date ($($dll.VersionInfo.FileVersion))."
    return
}
$running = @(Get-Process -Name Crysis,CrysisDedicatedServer,CrysisHeadlessServer,EditorLauncher,Editor -ErrorAction SilentlyContinue)
if ($running.Count) { throw 'Close running game/server/editor processes before installing.' }
foreach ($item in $plan | Where-Object PreviousSHA256) {
    New-Item -ItemType Directory -Path (Split-Path $item.Backup) -Force | Out-Null
    Copy-Item -LiteralPath $item.Target -Destination $item.Backup
    if ((Get-FileHash -LiteralPath $item.Backup -Algorithm SHA256).Hash -ne $item.PreviousSHA256) { throw 'Backup hash mismatch.' }
}
New-Item -ItemType Directory -Path $runtime -Force | Out-Null
$plan | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $runtime 'install-plan.json') -Encoding utf8
$attempted = [System.Collections.Generic.List[object]]::new()
try {
    foreach ($item in $plan) {
        New-Item -ItemType Directory -Path (Split-Path $item.Target) -Force | Out-Null
        $attempted.Add($item)
        Copy-Item -LiteralPath $item.Source -Destination $item.Target -Force
        if ((Get-FileHash -LiteralPath $item.Target -Algorithm SHA256).Hash -ne $item.SHA256) { throw "Installed hash mismatch: $($item.Target)" }
    }
} catch {
    $failure = $_
    foreach ($item in $attempted) {
        if ($item.PreviousSHA256) {
            Copy-Item -LiteralPath $item.Backup -Destination $item.Target -Force
            if ((Get-FileHash -LiteralPath $item.Target -Algorithm SHA256).Hash -ne $item.PreviousSHA256) {
                throw "Rollback verification failed; backup retained at $($item.Backup)"
            }
        } elseif (Test-Path -LiteralPath $item.Target) {
            Remove-Item -LiteralPath $item.Target
        }
    }
    throw $failure
}
$result = [pscustomobject]@{
    InstalledUTC = [DateTime]::UtcNow.ToString('o')
    GameRoot = $GameRoot
    Version = $dll.VersionInfo.FileVersion
    Configuration = $Configuration
    Files = $plan
}
$result | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $runtime 'installation.json') -Encoding utf8
Write-Output "Installed CrysisCoop $($result.Version): $modRoot"
