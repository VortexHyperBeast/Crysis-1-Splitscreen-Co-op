# Crysis split-screen co-op launcher (prototype).
# Starts the co-op server in the background, then one borderless game window
# per player in its own part of the screen, each tied to its own pad (and one
# of them to the keyboard and mouse). All windows join the server and the
# chapter starts by itself once everybody has loaded.
#
# Based on scripts/play.ps1 of CrysisCoop (MIT, Kroniver and CrysisCoop
# contributors).
param(
    [ValidateRange(1, 4)][int]$Players = 2,
    # Horizontal = stacked top/bottom, Vertical = side by side, Monitors = one per monitor.
    [ValidateSet('Horizontal', 'Vertical', 'Monitors')][string]$Layout = 'Horizontal',
    [string]$Chapter = 'Contact',
    [ValidateRange(1, 4)][int]$Difficulty = 2,
    # Player who also gets the keyboard and mouse (0 = nobody).
    [ValidateRange(0, 4)][int]$KeyboardPlayer = 1,
    # Pad for each player, in order, e.g. "0,1" (XInput index 0-3, -1 = none). Default: player N gets pad N-1.
    [string]$Pads,
    # Start the game with the in-game SPLITSCREEN CO-OP screen instead (default when no options are given).
    [switch]$Menu,
    # Started from the in-game screen: wait for that game window to close first.
    [int]$WaitForPid = 0,
    # Monitor index for Horizontal/Vertical layouts (0 = primary).
    [int]$Monitor = 0,
    # Play audio only in player 1's window.
    [switch]$SoundPlayer1Only,
    # Subtitles in every window: 0 off, 1 on, 2 cutscenes only.
    [ValidateRange(0, 2)][int]$Subtitles = 1,
    # Teammate tags and edge markers in every window (off by default).
    [switch]$TeammateTags,
    [ValidateRange(1024, 65533)][int]$Port = 64087,
    [string]$ExtraArgs = '',
    [string]$ServerExtraArgs = ''
)
$ErrorActionPreference = 'Stop'
$gameRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$bin = Join-Path $gameRoot 'Bin64'
$dataRoot = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Crysis SplitScreen'
$log = Join-Path $dataRoot 'Launcher.log'
New-Item -ItemType Directory -Path $dataRoot -Force | Out-Null
function Say([string]$Text, [string]$Color = 'Gray') { Write-Host $Text -ForegroundColor $Color; try { Add-Content -LiteralPath $log -Value ("{0:HH:mm:ss} {1}" -f (Get-Date), $Text) -ErrorAction Stop } catch { } }

$chapters = @(
    @('Contact', 'CoopIntro', '-coop_island -coop_intro'), @('Recovery', 'CoopVillage', '-coop_village'),
    @('Relic', 'CoopRescue', '-coop_rescue'), @('Assault', 'CoopHarbor', '-coop_harbor'),
    @('Onslaught', 'CoopTank', '-coop_tank'), @('Awakening', 'CoopMine', '-coop_mine'),
    @('Core', 'CoopCore', '-coop_core'), @('Paradise', 'CoopIce', '-coop_ice'),
    @('Exodus', 'CoopSphere', '-coop_sphere'), @('Ascension', 'CoopAscension', '-coop_ascension'),
    @('Reckoning', 'CoopFleet', '-coop_fleet'))

# c1-launcher (ccomrade, https://github.com/ccomrade/c1-launcher) runs several
# copies of the game and provides the headless server. It is downloaded from
# its official release page, never shipped with this mod.
# The level builder (CrysisCoop) writes UTF-8 text in Turkish; keep it in a log
# and show only our own English lines, so nothing appears garbled.
function Invoke-LevelBuilder {
    New-Item -ItemType Directory -Path $dataRoot -Force | Out-Null
    $log = Join-Path $dataRoot 'Levels.log'
    $ErrorActionPreference = 'Continue'  # stderr lines arrive as error records in Windows PowerShell
    $previous = [Console]::OutputEncoding
    try {
        [Console]::OutputEncoding = New-Object Text.UTF8Encoding($false)
        & (Join-Path $gameRoot 'Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe') --game $gameRoot 2>&1 | ForEach-Object { "$_" } | Out-File -LiteralPath $log -Encoding utf8
        $code = $LASTEXITCODE
    } finally { [Console]::OutputEncoding = $previous }
    if ($code -ne 0) { throw "Building the co-op levels failed (code $code). Details: $log" }
    Say 'Co-op levels ready.' 'Green'
}

function Install-C1Launcher {
    $client = Join-Path $bin 'CrysisSplitScreen.exe'
    $server = Join-Path $bin 'CrysisHeadlessServer.exe'
    # A 32-bit copy (from an older launcher) is replaced.
    $is64 = { param($path) if (-not (Test-Path -LiteralPath $path)) { return $false }
        $bytes = [IO.File]::ReadAllBytes($path); $pe = [BitConverter]::ToInt32($bytes, 0x3C); [BitConverter]::ToUInt16($bytes, $pe + 4) -eq 0x8664 }
    if ((& $is64 $client) -and (& $is64 $server)) { return }
    Say 'Downloading c1-launcher v8 (ccomrade) from GitHub...' 'Cyan'
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $release = Invoke-RestMethod -Uri 'https://api.github.com/repos/ccomrade/c1-launcher/releases/tags/v8' -Headers @{ 'User-Agent' = 'crysis-splitscreen' }
    $asset = $release.assets | Where-Object { $_.name -match '\.zip$' } | Select-Object -First 1
    if (-not $asset) { throw 'c1-launcher v8 download not found.' }
    $temp = Join-Path $env:TEMP ('c1-launcher-' + [guid]::NewGuid())
    New-Item -ItemType Directory -Path $temp | Out-Null
    try {
        $zip = Join-Path $temp $asset.name
        Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $zip -UseBasicParsing
        Expand-Archive -LiteralPath $zip -DestinationPath (Join-Path $temp 'x')
        $files = Get-ChildItem -LiteralPath (Join-Path $temp 'x') -Recurse -File
        $pick = { param($name) $files | Where-Object { $_.Name -eq $name -and $_.FullName -match '\\Crysis\\Bin64\\' } | Select-Object -First 1 }
        $c1Client = & $pick 'Crysis.exe'
        $c1Server = & $pick 'CrysisHeadlessServer.exe'
        if (-not $c1Client -or -not $c1Server) { throw "c1-launcher archive layout not recognised: $($files.FullName -join ', ')" }
        if (-not (& $is64 $c1Client.FullName) -or -not (& $is64 $c1Server.FullName)) { throw 'c1-launcher files are not 64-bit.' }
        # The Steam Crysis.exe stays untouched; ours runs under its own name.
        Copy-Item -LiteralPath $c1Client.FullName -Destination $client -Force
        Copy-Item -LiteralPath $c1Server.FullName -Destination $server -Force
        Say 'c1-launcher installed as Bin64\CrysisSplitScreen.exe and Bin64\CrysisHeadlessServer.exe.' 'Green'
    } finally { Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue }
}

# Real pixels, not Windows display scaling: this script and the game windows.
Add-Type -Namespace Split -Name Dpi -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();'
[void][Split.Dpi]::SetProcessDPIAware()
function Set-HighDpiAware([string]$Exe) {
    $key = 'HKCU:\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers'
    if (-not (Test-Path $key)) { New-Item -Path $key -Force | Out-Null }
    Set-ItemProperty -Path $key -Name $Exe -Value '~ HIGHDPIAWARE'
}

function Get-Regions {
    Add-Type -AssemblyName System.Windows.Forms
    $screens = [System.Windows.Forms.Screen]::AllScreens
    $regions = @()
    if ($Layout -eq 'Monitors') {
        if ($screens.Count -lt $Players) { throw "Layout Monitors needs $Players monitors; found $($screens.Count)." }
        $ordered = @($screens | Sort-Object { -not $_.Primary }, { $_.Bounds.X })
        for ($i = 0; $i -lt $Players; ++$i) { $b = $ordered[$i].Bounds; $regions += , @($b.X, $b.Y, $b.Width, $b.Height) }
        return $regions
    }
    $screen = if ($Monitor -gt 0 -and $Monitor -lt $screens.Count) { $screens[$Monitor] } else { [System.Windows.Forms.Screen]::PrimaryScreen }
    $b = $screen.Bounds
    if ($Players -eq 1) { return , @(, @($b.X, $b.Y, $b.Width, $b.Height)) }
    if ($Players -eq 2) {
        if ($Layout -eq 'Vertical') { $w = [int]($b.Width / 2); return @(@($b.X, $b.Y, $w, $b.Height), @(($b.X + $w), $b.Y, ($b.Width - $w), $b.Height)) }
        $h = [int]($b.Height / 2); return @(@($b.X, $b.Y, $b.Width, $h), @($b.X, ($b.Y + $h), $b.Width, ($b.Height - $h)))
    }
    $w = [int]($b.Width / 2); $h = [int]($b.Height / 2)
    $quarters = @(@($b.X, $b.Y, $w, $h), @(($b.X + $w), $b.Y, ($b.Width - $w), $h), @($b.X, ($b.Y + $h), $w, ($b.Height - $h)), @(($b.X + $w), ($b.Y + $h), ($b.Width - $w), ($b.Height - $h)))
    if ($Players -eq 3) { return @(@($b.X, $b.Y, $b.Width, $h), $quarters[2], $quarters[3]) }
    return $quarters
}

# The players run windowed in the same profile and save r_Fullscreen = 0; a fullscreen menu start on top of that crashes the game.
function Reset-MenuFullscreen([string]$profile) {
    $cfg = Join-Path $profile 'game.cfg'
    if (-not (Test-Path -LiteralPath $cfg)) { return }
    $text = [IO.File]::ReadAllText($cfg)
    $fixed = [regex]::Replace($text, '(?im)^(\s*r_Fullscreen\s*=\s*)0', '${1}1')
    if ($fixed -ne $text) { [IO.File]::WriteAllText($cfg, $fixed) }
}

$server = $null
if ($PSBoundParameters.Count -eq 0) { $Menu = $true }
try {
    if ($WaitForPid) { try { Wait-Process -Id $WaitForPid -Timeout 60 -ErrorAction Stop } catch { } }
    if ($Menu) {
        Install-C1Launcher
        Set-HighDpiAware (Join-Path $bin 'CrysisSplitScreen.exe')
        Say 'Checking the co-op levels (the first start builds them from your game files and can take a few minutes)...'
        Invoke-LevelBuilder
                # Player 1's profile runs the menu; F2 or BACK + START opens SPLITSCREEN CO-OP.
        Add-Type -AssemblyName System.Windows.Forms
        $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
        $profile = Join-Path $dataRoot 'Player1'
        New-Item -ItemType Directory -Path $profile -Force | Out-Null
        Reset-MenuFullscreen $profile
        $menuArgs = @('-root', ('"' + $profile + '"'), '-mod', 'CrysisCoop', '-dx10', '-userpath', ('"' + $profile + '"'), '-logfile', 'Menu.log',
            '+r_Fullscreen', '1', '+r_Width', "$($b.Width)", '+r_Height', "$($b.Height)", '+g_startFirstTime', '0')
        if ($ExtraArgs) { $menuArgs += ($ExtraArgs -split ' ') }
        Start-Process -FilePath (Join-Path $bin 'CrysisSplitScreen.exe') -ArgumentList $menuArgs -WorkingDirectory $gameRoot | Out-Null
        Say 'Game started. In the main menu press F2 or BACK + START for SPLITSCREEN CO-OP.' 'Green'
        exit 0
    }
    Say "Crysis split-screen co-op: $Players players, layout $Layout, chapter $Chapter" 'Cyan'
    if (Get-Process -Name CrysisSplitScreen, CrysisHeadlessServer -ErrorAction SilentlyContinue) { throw 'A split-screen game is already running. Close it first.' }
    if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP port $Port is in use." }
    $start = $chapters | Where-Object { $_[0] -eq $Chapter -or $_[1] -eq $Chapter } | Select-Object -First 1
    if (-not $start) { $n = 0; if ([int]::TryParse($Chapter, [ref]$n) -and $n -ge 1 -and $n -le $chapters.Count) { $start = $chapters[$n - 1] } }
    if (-not $start) { throw "Unknown chapter '$Chapter'. Use 1-11 or a name like Contact." }
    $lobby = [array]::IndexOf($chapters, $start)
    $padList = if ($Pads) { @($Pads -split '[,; ]+' | Where-Object { $_ -ne '' } | ForEach-Object { [int]$_ }) } else { @(0..($Players - 1)) }
    $regions = @(Get-Regions)

    Install-C1Launcher
    Set-HighDpiAware (Join-Path $bin 'CrysisSplitScreen.exe')
    Say 'Checking the co-op levels (the first start builds them from your game files and can take a few minutes)...'
    Invoke-LevelBuilder
    
    $serverRoot = Join-Path $dataRoot 'Server'
    New-Item -ItemType Directory -Path $serverRoot -Force | Out-Null
    $serverLog = Join-Path $serverRoot 'CoopServer.log'
    Remove-Item -LiteralPath $serverLog -ErrorAction SilentlyContinue
    $serverArgs = @('-root', ('"' + $serverRoot + '"'), '-mod', 'CrysisCoop', '-coop_ai', '-coop_quietlog') + ($start[2] -split ' ') +
        @('-coop_lobby', "$lobby", '-coop_difficulty', "$Difficulty", '-split_players', "$Players", '-userpath', ('"' + $serverRoot + '"'), '-logfile', 'CoopServer.log',
        '+con_restricted', '0', '+g_startFirstTime', '0', '+sv_port', "$Port", '+sv_bind', '127.0.0.1', '+sv_lanonly', '1', '+sv_cheatprotection', '0',
        '+sv_gamerules', 'InstantAction', '+sv_maxplayers', '4', '+g_timelimit', '0', '+coop_upnp', '0', '+coop_nat', '0',
        '+map', ('"' + $start[1] + ' x"'))
    if ($ServerExtraArgs) { $serverArgs = @($ServerExtraArgs -split ' ') + $serverArgs }
    Say "Starting the server: $($start[0]) ($($start[1]))..." 'Cyan'
    $server = Start-Process -FilePath (Join-Path $bin 'CrysisHeadlessServer.exe') -ArgumentList $serverArgs -WorkingDirectory $gameRoot -WindowStyle Hidden -PassThru
    $deadline = [DateTime]::UtcNow.AddSeconds(240)
    $ready = $false
    while (-not $ready) {
        if ($server.HasExited) { throw "The server closed. Log: $serverLog" }
        if ([DateTime]::UtcNow -gt $deadline) { throw "The server was not ready in 4 minutes. Log: $serverLog" }
        Start-Sleep -Seconds 2
        if (Test-Path -LiteralPath $serverLog) {
            $stream = [IO.File]::Open($serverLog, 'Open', 'Read', 'ReadWrite')
            try { $ready = (New-Object IO.StreamReader $stream).ReadToEnd().Contains('AI level ready role=0 server=1') } finally { $stream.Dispose() }
        }
    }

    Say 'Server ready, starting the players...' 'Cyan'
    $clients = @()
    # The keyboard player starts last so their window ends up in front.
    $order = @(1..$Players | Sort-Object { $_ -eq $KeyboardPlayer })
    foreach ($player in $order) {
        $r = $regions[$player - 1]
        $pad = if ($player -le $padList.Count) { $padList[$player - 1] } else { -1 }
        $profile = Join-Path $dataRoot "Player$player"
        New-Item -ItemType Directory -Path $profile -Force | Out-Null
        # -root puts the player's log and settings in their own folder, as the server's.
        $launchArgs = @('-root', ('"' + $profile + '"'), '-mod', 'CrysisCoop', '-dx10', '-userpath', ('"' + $profile + '"'), '-logfile', "Player$player.log",
            '-split_player', "$player", '-split_pad', "$pad", '-split_rect', ('{0},{1},{2},{3}' -f $r[0], $r[1], $r[2], $r[3]))
        $launchArgs += @('-split_subtitles', "$Subtitles")
        if ($TeammateTags) { $launchArgs += @('-split_tags', '1') }
        # Cutscenes play once per monitor: the first player on each monitor's window covers it
        # while the scene runs (the others stay behind it), then the split comes back.
        $center = New-Object System.Drawing.Point(([int]$r[0] + [int]($r[2] / 2)), ([int]$r[1] + [int]($r[3] / 2)))
        $cinemaBounds = [System.Windows.Forms.Screen]::FromPoint($center).Bounds
        $lead = $true
        for ($other = 1; $other -lt $player; ++$other) {
            $o = $regions[$other - 1]
            $otherCenter = New-Object System.Drawing.Point(([int]$o[0] + [int]($o[2] / 2)), ([int]$o[1] + [int]($o[3] / 2)))
            if ([System.Windows.Forms.Screen]::FromPoint($otherCenter).Bounds -eq $cinemaBounds) { $lead = $false }
        }
        if ($lead -and ($cinemaBounds.Width -ne $r[2] -or $cinemaBounds.Height -ne $r[3])) {
            $launchArgs += @('-split_cinema', ('{0},{1},{2},{3}' -f $cinemaBounds.X, $cinemaBounds.Y, $cinemaBounds.Width, $cinemaBounds.Height))
        }
        if ($player -eq $KeyboardPlayer) { $launchArgs += @('-split_kbm', '1') }
        if ($SoundPlayer1Only -and $player -ne 1) { $launchArgs += @('-split_mute', '1') }
        $launchArgs += @('+r_Fullscreen', '0', '+r_Width', "$($r[2])", '+r_Height', "$($r[3])", '+g_startFirstTime', '0')
        # Four copies of the game fill 12 GB: medium textures (each view is a quarter of the screen) save memory.
        if ($Players -ge 4) { $launchArgs += @('+sys_spec_Texture', '2') }
        if ($ExtraArgs) { $launchArgs += ($ExtraArgs -split ' ') }
        $launchArgs += @('+name', "Player$player")   # named before joining: no "Nomad connected"
        $launchArgs += @('+connect', '127.0.0.1', "$Port")
        Say ("Player {0}: pad {1}{2}, region {3}" -f $player, $pad, $(if ($player -eq $KeyboardPlayer) { ' + keyboard/mouse' } else { '' }), ($r -join ','))
        $clients += Start-Process -FilePath (Join-Path $bin 'CrysisSplitScreen.exe') -ArgumentList $launchArgs -WorkingDirectory $gameRoot -PassThru
        Start-Sleep -Seconds 3
    }
    Say 'All players started. The chapter begins once everyone has loaded.' 'Green'
    Say 'Keep this window open: closing every game window stops the server.'
    while (@($clients | Where-Object { -not $_.HasExited }).Count) {
        if ($server.HasExited) { Say 'The server closed.' 'Yellow'; break }
        Start-Sleep -Seconds 2
    }
} catch {
    Say "ERROR: $($_.Exception.Message)" 'Red'
    if (-not $env:SPLIT_NOPAUSE) { $null = Read-Host 'Press Enter to close' }
    exit 1
} finally {
    if ($server -and -not $server.HasExited) { $server.Kill(); $server.WaitForExit() }
    # The campaign is over and the credits have rolled: back to the main menu (SPLITSCREEN CO-OP screen).
    if ($serverLog -and (Test-Path -LiteralPath $serverLog) -and (Select-String -LiteralPath $serverLog -Pattern 'COOP campaign complete' -Quiet)) {
        Say 'Campaign complete. Back to the menu.' 'Green'
        Add-Type -AssemblyName System.Windows.Forms
        $profile = Join-Path $dataRoot 'Player1'
        $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
        Reset-MenuFullscreen $profile
        $menuArgs = @('-root', ('"' + $profile + '"'), '-mod', 'CrysisCoop', '-dx10', '-userpath', ('"' + $profile + '"'), '-logfile', 'Menu.log',
            '+r_Fullscreen', '1', '+r_Width', "$($b.Width)", '+r_Height', "$($b.Height)", '+g_startFirstTime', '0')
        Start-Process -FilePath (Join-Path $bin 'CrysisSplitScreen.exe') -ArgumentList $menuArgs -WorkingDirectory $gameRoot | Out-Null
    }
}
