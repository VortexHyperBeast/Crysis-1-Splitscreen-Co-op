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
    # Horizontal = stacked top/bottom, Vertical = side by side, Monitors = one per monitor
    # (more players than monitors: the first monitors are shared, top and bottom).
    [ValidateSet('Horizontal', 'Vertical', 'Monitors')][string]$Layout = 'Horizontal',
    [string]$Chapter = 'Contact',
    [ValidateRange(1, 4)][int]$Difficulty = 2,
    # Player who also gets the keyboard and mouse (0 = nobody).
    [ValidateRange(0, 4)][int]$KeyboardPlayer = 1,
    # Pad for each player, in order, e.g. "0,1" (XInput index 0-3, x = none). Default: player N gets pad N-1.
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
    # For test scripts only: the helpers in Code/SplitTest.h.
    [switch]$TestHelpers,
    # For test scripts only: other window places, as player=x,y,width,height, e.g. '1=-200,0,960,540;2=0,540,960,540'.
    [string]$TestRects = '',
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
function Say([string]$Text, [string]$Color = 'Gray') { Write-Host $Text -ForegroundColor $Color; if ($script:splash) { $script:splash.Text = $Text }; try { Add-Content -LiteralPath $log -Value ("{0:HH:mm:ss} {1}" -f (Get-Date), $Text) -ErrorAction Stop } catch { } }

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
        if ($screens.Count -lt [Math]::Min(2, $Players)) { throw "Layout Monitors needs at least 2 monitors; found $($screens.Count)." }
        $ordered = @($screens | Sort-Object { -not $_.Primary }, { $_.Bounds.Height -gt $_.Bounds.Width }, { $_.Bounds.X })   # upright monitors last
        $used = [Math]::Min($screens.Count, $Players)
        # More players than monitors: upright ones are shared first (two good views, one above the other).
        $sharing = @(0..($used - 1) | Sort-Object { $ordered[$_].Bounds.Height -le $ordered[$_].Bounds.Width }, { $_ } | Select-Object -First ($Players % $used))
        for ($i = 0; $i -lt $used; ++$i) {
            $b = $ordered[$i].Bounds
            $share = [Math]::Floor($Players / $used)
            if ($sharing -contains $i) { ++$share }
            if ($share -eq 1 -and $b.Height -gt $b.Width) {
                # Alone on an upright monitor: the HUD grows with the height and would run off the sides
                # of a view this narrow. The view keeps a 9:8 shape in the middle, black around it.
                $h = [int][Math]::Min($b.Height, [Math]::Floor($b.Width * 8 / 9))
                $regions += , @($b.X, ($b.Y + [int][Math]::Floor(($b.Height - $h) / 2)), $b.Width, $h)
                continue
            }
            $top = 0
            for ($n = 1; $n -le $share; ++$n) {
                $bottom = [int][Math]::Floor($b.Height * $n / $share)
                $regions += , @($b.X, ($b.Y + $top), $b.Width, ($bottom - $top))
                $top = $bottom
            }
        }
        return $regions
    }
    $screen = if ($Monitor -gt 0 -and $Monitor -lt $screens.Count) { $screens[$Monitor] } else { [System.Windows.Forms.Screen]::PrimaryScreen }
    $b = $screen.Bounds
    if ($Players -eq 1) { return , @($b.X, $b.Y, $b.Width, $b.Height) }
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

# The game starts its log anew each time: the last five of each stay in the folder "Old logs", with the time they ended.
function Keep-Log([string]$path) {
    if (-not (Test-Path -LiteralPath $path)) { return }
    try {
        $folder = Join-Path $dataRoot 'Old logs'
        New-Item -ItemType Directory -Path $folder -Force | Out-Null
        $name = [IO.Path]::GetFileNameWithoutExtension($path)
        $ended = (Get-Item -LiteralPath $path).LastWriteTime.ToString('yyyy-MM-dd_HH-mm-ss')
        Move-Item -LiteralPath $path -Destination (Join-Path $folder "$name $ended.log") -Force
        Get-ChildItem -LiteralPath $folder -Filter "$name *.log" | Sort-Object Name -Descending | Select-Object -Skip 5 | Remove-Item -Force
    } catch { }
}

# The graphics levels chosen in the menu are saved in player 1's profile only; every window gets the same ones.
function Get-MenuGraphics {
    $cfg = Join-Path (Join-Path $dataRoot 'Player1') 'game.cfg'
    $found = @()
    if (Test-Path -LiteralPath $cfg) {
        foreach ($match in [regex]::Matches([IO.File]::ReadAllText($cfg), '(?im)^\s*(sys_spec_[a-z]+)\s*=\s*"?([1-4])"?\s*$')) {
            if ($match.Groups[1].Value -ne 'sys_spec_Full') { $found += @(('+' + $match.Groups[1].Value), $match.Groups[2].Value) }
        }
    }
    return $found
}

# The main menu, full screen, in player 1's profile; F2 or BACK + START opens SPLITSCREEN CO-OP.
function Start-MenuWindow([string]$Extra) {
    Add-Type -AssemblyName System.Windows.Forms
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $profile = Join-Path $dataRoot 'Player1'
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    Reset-MenuFullscreen $profile
    $menuArgs = @('-root', ('"' + $profile + '"'), '-mod', 'CrysisCoop', '-dx10', '-userpath', ('"' + $profile + '"'), '-logfile', 'Menu.log',
        '+r_Fullscreen', '1', '+r_Width', "$($b.Width)", '+r_Height', "$($b.Height)", '+g_startFirstTime', '0')
    if ($TestHelpers) { $menuArgs += '-split_test' }
    if ($Extra) { $menuArgs += ($Extra -split ' ') }
    Start-Process -FilePath (Join-Path $bin 'CrysisSplitScreen.exe') -ArgumentList $menuArgs -WorkingDirectory $gameRoot | Out-Null
}

# Started from the menu: a dark screen with what is going on, instead of the bare desktop, until the
# players' windows are there. It has a thread of its own, so it keeps drawing while the script waits.
$splash = $null
function Show-Splash {
    if (-not $WaitForPid -or $script:splash) { return }
    try {
        $state = [hashtable]::Synchronized(@{ Text = ''; Close = $false })
        $space = [runspacefactory]::CreateRunspace()
        $space.ApartmentState = 'STA'; $space.ThreadOptions = 'ReuseThread'
        $space.Open()
        $space.SessionStateProxy.SetVariable('state', $state)
        $shell = [powershell]::Create()
        $shell.Runspace = $space
        [void]$shell.AddScript({
            Add-Type -AssemblyName System.Windows.Forms, System.Drawing
            $form = New-Object System.Windows.Forms.Form
            $form.FormBorderStyle = 'None'; $form.StartPosition = 'Manual'; $form.ShowInTaskbar = $false
            $form.Text = 'Split-screen co-op'
            $form.Bounds = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
            $form.BackColor = [System.Drawing.Color]::FromArgb(5, 8, 8)
            $add = { param($size, $color, $top)
                $label = New-Object System.Windows.Forms.Label
                $label.AutoSize = $false; $label.TextAlign = 'MiddleCenter'; $label.ForeColor = $color
                $label.Font = New-Object System.Drawing.Font('Segoe UI', $size, [System.Drawing.GraphicsUnit]::Pixel)
                $label.SetBounds(0, [int]($form.Height * $top), $form.Width, [int]($size * 2))
                $form.Controls.Add($label)
                $label }
            $title = & $add ([single]($form.Height / 22)) ([System.Drawing.Color]::FromArgb(158, 219, 122)) 0.42
            $title.Text = 'SPLITSCREEN CO-OP'
            $line = & $add ([single]($form.Height / 48)) ([System.Drawing.Color]::Gainsboro) 0.53
            $timer = New-Object System.Windows.Forms.Timer
            $timer.Interval = 200
            $timer.Add_Tick({ if ($state.Close) { $form.Close() } elseif ($line.Text -ne $state.Text) { $line.Text = $state.Text } })
            $timer.Start()
            # The menu's window waits for this before it closes.
            $form.Add_Shown({ $form.Refresh(); try { $ready = [System.Threading.EventWaitHandle]::OpenExisting('Local\CrysisSplitScreenReady'); [void]$ready.Set(); $ready.Close() } catch { } })
            [System.Windows.Forms.Application]::Run($form)
        })
        [void]$shell.BeginInvoke()
        $script:splash = $state
    } catch { }
}
function Hide-Splash { if ($script:splash) { $script:splash.Close = $true; $script:splash = $null } }

# Black behind a view that does not fill its upright monitor, for as long as the game runs.
$backdrop = $null
function Show-Backdrop($Regions) {
    if ($Layout -ne 'Monitors' -or $script:backdrop) { return }
    $bare = @([System.Windows.Forms.Screen]::AllScreens | ForEach-Object { $_.Bounds } | Where-Object {
        $b = $_
        $b.Height -gt $b.Width -and @($Regions | Where-Object { $_[0] -eq $b.X -and $_[1] -gt $b.Y -and $_[1] -lt $b.Bottom }).Count -eq 1 -and
            -not @($Regions | Where-Object { $_[0] -eq $b.X -and $_[1] -eq $b.Y }).Count })
    if (-not $bare.Count) { return }
    try {
        $state = [hashtable]::Synchronized(@{ Close = $false; Bounds = $bare[0] })
        $space = [runspacefactory]::CreateRunspace()
        $space.ApartmentState = 'STA'; $space.ThreadOptions = 'ReuseThread'
        $space.Open()
        $space.SessionStateProxy.SetVariable('state', $state)
        $shell = [powershell]::Create()
        $shell.Runspace = $space
        [void]$shell.AddScript({
            Add-Type -AssemblyName System.Windows.Forms, System.Drawing
            $form = New-Object System.Windows.Forms.Form
            $form.FormBorderStyle = 'None'; $form.StartPosition = 'Manual'; $form.ShowInTaskbar = $false
            $form.Text = 'Split-screen co-op background'
            $form.Bounds = $state.Bounds
            $form.BackColor = [System.Drawing.Color]::Black
            $form.TopMost = $true   # over the taskbar; the game's windows keep themselves above it
            $timer = New-Object System.Windows.Forms.Timer
            $timer.Interval = 200
            $timer.Add_Tick({ if ($state.Close) { $form.Close() } })
            $timer.Start()
            [System.Windows.Forms.Application]::Run($form)
        })
        [void]$shell.BeginInvoke()
        $script:backdrop = $state
    } catch { }
}
function Hide-Backdrop { if ($script:backdrop) { $script:backdrop.Close = $true; $script:backdrop = $null } }

# A server left behind (the launcher window was closed or killed) keeps the port and the exe
# busy with nothing on screen to close: end it, but only our own, and only without its launcher.
function Stop-OrphanServer {
    foreach ($process in @(Get-CimInstance Win32_Process -Filter "Name = 'CrysisHeadlessServer.exe'" -ErrorAction SilentlyContinue)) {
        if ("$($process.CommandLine)" -notmatch '-split_players') { continue }
        $parent = Get-Process -Id $process.ParentProcessId -ErrorAction SilentlyContinue
        if ($parent -and $parent.ProcessName -match 'powershell|pwsh') { continue }
        if (Get-Process -Name CrysisSplitScreen -ErrorAction SilentlyContinue) { continue }
        Say 'Closing a co-op server left over from an earlier session.' 'Yellow'
        Stop-Process -Id $process.ProcessId -Force -ErrorAction SilentlyContinue
        Start-Sleep -Seconds 1
    }
}

# BACK + START held on a pad (XInput index), read while its player has no window.
$xinput = $null
function Test-JoinButtons([int]$Pad) {
    if ($null -eq $script:xinput) {
        foreach ($dll in 'xinput1_4.dll', 'xinput1_3.dll', 'xinput9_1_0.dll') {
            try {
                $type = Add-Type -Namespace Split -Name ('Pad' + ($dll -replace '\W', '_')) -PassThru -ErrorAction Stop `
                    -MemberDefinition "[DllImport(`"$dll`")] public static extern int XInputGetState(int user, byte[] state);"
                [void]$type::XInputGetState(0, (New-Object byte[] 16))
                $script:xinput = $type
                break
            } catch { }
        }
        if ($null -eq $script:xinput) { $script:xinput = $false }
    }
    if (-not $script:xinput -or $Pad -lt 0) { return $false }
    $state = New-Object byte[] 16
    return ($script:xinput::XInputGetState($Pad, $state) -eq 0) -and (($state[4] -band 0x30) -eq 0x30)
}

$server = $null
$toMenu = $false
Show-Splash
if (@($PSBoundParameters.Keys | Where-Object { $_ -ne 'TestHelpers' }).Count -eq 0) { $Menu = $true }
try {
    if ($WaitForPid) { try { Wait-Process -Id $WaitForPid -Timeout 60 -ErrorAction Stop } catch { } }
    if ($Menu) {
        Install-C1Launcher
        Set-HighDpiAware (Join-Path $bin 'CrysisSplitScreen.exe')
        Say 'Checking the co-op levels (the first start builds them from your game files and can take a few minutes)...'
        Invoke-LevelBuilder
        Start-MenuWindow $ExtraArgs
        Say 'Game started. In the main menu press F2 or BACK + START for SPLITSCREEN CO-OP.' 'Green'
        exit 0
    }
    Say "Crysis split-screen co-op: $Players players, layout $Layout, chapter $Chapter" 'Cyan'
    Stop-OrphanServer
    if (Get-Process -Name CrysisSplitScreen, CrysisHeadlessServer -ErrorAction SilentlyContinue) { throw 'A split-screen game is already running. Close it first.' }
    if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP port $Port is in use." }
    $start = $chapters | Where-Object { $_[0] -eq $Chapter -or $_[1] -eq $Chapter } | Select-Object -First 1
    if (-not $start) { $n = 0; if ([int]::TryParse($Chapter, [ref]$n) -and $n -ge 1 -and $n -le $chapters.Count) { $start = $chapters[$n - 1] } }
    if (-not $start) { throw "Unknown chapter '$Chapter'. Use 1-11 or a name like Contact." }
    $lobby = [array]::IndexOf($chapters, $start)
    $padList = if ($Pads) { @($Pads -split '[,; ]+' | Where-Object { $_ -ne '' } | ForEach-Object { $n = 0; if ([int]::TryParse($_, [ref]$n) -and $n -ge 0 -and $n -le 3) { $n } else { -1 } }) } else { @(0..($Players - 1)) }
    $regions = @(Get-Regions)
    foreach ($entry in @($TestRects -split ';' | Where-Object { $_.Trim() })) {
        if ($entry -notmatch '^\s*([1-4])=(-?\d+),(-?\d+),(\d+),(\d+)\s*$' -or [int]$Matches[1] -gt $Players) { throw "TestRects: '$entry' is not player=x,y,width,height." }
        $regions[[int]$Matches[1] - 1] = @([int]$Matches[2], [int]$Matches[3], [int]$Matches[4], [int]$Matches[5])
    }

    Install-C1Launcher
    Set-HighDpiAware (Join-Path $bin 'CrysisSplitScreen.exe')
    Say 'Checking the co-op levels (the first start builds them from your game files and can take a few minutes)...'
    Invoke-LevelBuilder
    
    $serverRoot = Join-Path $dataRoot 'Server'
    New-Item -ItemType Directory -Path $serverRoot -Force | Out-Null
    $serverLog = Join-Path $serverRoot 'CoopServer.log'
    function Start-CoopServer {
    Keep-Log $serverLog
    Remove-Item -LiteralPath $serverLog -ErrorAction SilentlyContinue
    $serverArgs = @('-root', ('"' + $serverRoot + '"'), '-mod', 'CrysisCoop', '-coop_ai', '-coop_quietlog') + ($start[2] -split ' ') +
        @('-coop_lobby', "$lobby", '-coop_difficulty', "$Difficulty", '-split_players', "$Players", '-userpath', ('"' + $serverRoot + '"'), '-logfile', 'CoopServer.log',
        '+con_restricted', '0', '+g_startFirstTime', '0', '+sv_port', "$Port", '+sv_bind', '127.0.0.1', '+sv_lanonly', '1', '+sv_cheatprotection', '0',
        '+sv_gamerules', 'InstantAction', '+sv_maxplayers', '4', '+g_timelimit', '0', '+coop_upnp', '0', '+coop_nat', '0',
        '+map', ('"' + $start[1] + ' x"'))
    if ($TestHelpers) { $serverArgs = @('-split_test', '-devmode') + $serverArgs }
    if ($ServerExtraArgs) { $serverArgs = @($ServerExtraArgs -split ' ') + $serverArgs }
    Say "Starting the server: $($start[0]) ($($start[1]))..." 'Cyan'
    $script:server = Start-Process -FilePath (Join-Path $bin 'CrysisHeadlessServer.exe') -ArgumentList $serverArgs -WorkingDirectory $gameRoot -WindowStyle Hidden -PassThru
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
    }

    # Opens one player's window; its process.
    function Start-Player([int]$player) {
        $r = $regions[$player - 1]
        $pad = if ($player -le $padList.Count) { $padList[$player - 1] } else { -1 }
        $profile = Join-Path $dataRoot "Player$player"
        New-Item -ItemType Directory -Path $profile -Force | Out-Null
        Keep-Log (Join-Path $profile "Player$player.log")
        # The r in front of a rectangle: a monitor left of the main one starts at a negative x, and
        # the game would take "-1440,..." for the next switch.
        # -root puts the player's log and settings in their own folder, as the server's.
        $launchArgs = @('-root', ('"' + $profile + '"'), '-mod', 'CrysisCoop', '-dx10', '-userpath', ('"' + $profile + '"'), '-logfile', "Player$player.log",
            '-split_player', "$player", '-split_rect', ('r{0},{1},{2},{3}' -f $r[0], $r[1], $r[2], $r[3]))
        if ($pad -ge 0) { $launchArgs += @('-split_pad', "$pad") }
        $launchArgs += @('-split_subtitles', "$Subtitles")
        if ($TeammateTags) { $launchArgs += @('-split_tags', '1') }
        # Cutscenes play once per monitor: the first player on each monitor's window covers it
        # while the scene runs (the others stay behind it), then the split comes back. Not on an
        # upright monitor: a view that high and narrow would show only the middle third of the scene.
        $center = New-Object System.Drawing.Point(([int]$r[0] + [int]($r[2] / 2)), ([int]$r[1] + [int]($r[3] / 2)))
        $cinemaBounds = [System.Windows.Forms.Screen]::FromPoint($center).Bounds
        $lead = $true
        for ($other = 1; $other -lt $player; ++$other) {
            $o = $regions[$other - 1]
            $otherCenter = New-Object System.Drawing.Point(([int]$o[0] + [int]($o[2] / 2)), ([int]$o[1] + [int]($o[3] / 2)))
            if ([System.Windows.Forms.Screen]::FromPoint($otherCenter).Bounds -eq $cinemaBounds) { $lead = $false }
        }
        foreach ($note in 'rejoin.txt', 'left.txt') { Remove-Item -LiteralPath (Join-Path $profile $note) -ErrorAction SilentlyContinue }
        if ($lead -and $cinemaBounds.Height -le $cinemaBounds.Width -and ($cinemaBounds.Width -ne $r[2] -or $cinemaBounds.Height -ne $r[3])) {
            $launchArgs += @('-split_cinema', ('r{0},{1},{2},{3}' -f $cinemaBounds.X, $cinemaBounds.Y, $cinemaBounds.Width, $cinemaBounds.Height))
        }
        if ($player -eq $KeyboardPlayer) { $launchArgs += @('-split_kbm', '1') }
        if ($SoundPlayer1Only -and $player -ne 1) { $launchArgs += @('-split_mute', '1') }
        $launchArgs += @('+r_Fullscreen', '0', '+r_Width', "$($r[2])", '+r_Height', "$($r[3])", '+g_startFirstTime', '0')
        if ($player -ne 1) { $launchArgs += @(Get-MenuGraphics) }
        # Four copies of the game fill 12 GB: medium textures (each view is a quarter of the screen) save memory.
        if ($Players -ge 4) { $launchArgs += @('+sys_spec_Texture', '2') }
        # A server in dev mode does not answer clients that are not.
        if ($TestHelpers) { $launchArgs += '-split_test' }
        if ($TestHelpers -or (@($ServerExtraArgs -split ' ') -contains '-devmode')) { $launchArgs += '-devmode' }
        if ($ExtraArgs) { $launchArgs += ($ExtraArgs -split ' ') }
        $launchArgs += @('+name', "Player$player")   # named before joining: no "Nomad connected"
        $launchArgs += @('+connect', '127.0.0.1', "$Port")
        Say ("Player {0}: pad {1}{2}, region {3}" -f $player, $pad, $(if ($player -eq $KeyboardPlayer) { ' + keyboard/mouse' } else { '' }), ($r -join ','))
        $process = Start-Process -FilePath (Join-Path $bin 'CrysisSplitScreen.exe') -ArgumentList $launchArgs -WorkingDirectory $gameRoot -PassThru
        $null = $process.Handle   # keeps the exit code readable after it closes
        $born[$player] = [DateTime]::UtcNow
        $gone.Remove($player); $frozen.Remove($player)
        return $process
    }

    # A window that stopped answering Windows. Loading a level can look the same for a while.
    function Test-Frozen($Process) {
        if (-not $script:hungApi) { $script:hungApi = Add-Type -Name HungApi -Namespace Split -PassThru -MemberDefinition '[DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr window);' }
        try {
            if ($Process.MainWindowHandle -eq [IntPtr]::Zero) { $Process.Refresh(); return $false }
            return $script:hungApi::IsHungAppWindow($Process.MainWindowHandle)
        } catch { return $false }
    }

    function Test-CampaignComplete {
        return (Test-Path -LiteralPath $serverLog) -and (Select-String -LiteralPath $serverLog -Pattern 'COOP campaign complete' -Quiet)
    }

    # When each player's window started, was seen closed, and stopped answering.
    $born = @{}; $gone = @{}; $frozen = @{}
    Start-CoopServer
    Say 'Server ready, starting the players...' 'Cyan'
    Show-Backdrop $regions
    # The keyboard player starts last so their window ends up in front.
    $order = @(1..$Players | Sort-Object { $_ -eq $KeyboardPlayer })
    $clients = @{}; $returns = @{}; $held = @{}
    foreach ($player in $order) {
        $clients[$player] = Start-Player $player
        $returns[$player] = 0; $held[$player] = 0
        Start-Sleep -Seconds 3
    }
    Say 'All players started. The chapter begins once everyone has loaded.' 'Green'
    Say 'Keep this window open: closing every game window stops the server.'
    $recoveries = 0
    $recoveredAt = [DateTime]::UtcNow
    $windowsBy = [DateTime]::UtcNow.AddSeconds(45)
    while ($true) {
        # Every player's window is there: the dark screen behind them can go.
        if ($script:splash -and ([DateTime]::UtcNow -gt $windowsBy -or
            -not @($clients.Values | Where-Object { -not $_.HasExited -and $_.MainWindowHandle -eq [IntPtr]::Zero }).Count)) { Hide-Splash }
        if ($server.HasExited) {
            # The server stopped under the players: start it again at the chapter they had reached.
            # A long session may lose the server now and then; twice within 10 minutes of a start is a real fault.
            if (([DateTime]::UtcNow - $recoveredAt).TotalMinutes -ge 10) { $recoveries = 0 }
            if ($recoveries -ge 2 -or $clients.Count -eq 0 -or (Test-CampaignComplete)) { Say 'The server closed.' 'Yellow'; break }
            ++$recoveries
            $recoveredAt = [DateTime]::UtcNow
            Show-Splash
            $windowsBy = [DateTime]::UtcNow.AddSeconds(300)
            Say "The server stopped (code $($server.ExitCode)). Starting it again..." 'Yellow'
            $playing = @($order | Where-Object { $clients.ContainsKey($_) })
            foreach ($player in $playing) { if (-not $clients[$player].HasExited) { $clients[$player].Kill(); $clients[$player].WaitForExit() } }
            $progress = Join-Path $dataRoot 'progress.cfg'
            if ((Test-Path -LiteralPath $progress) -and ([IO.File]::ReadAllText($progress) -match '(?m)^chapter (\d+)') -and [int]$Matches[1] -lt $chapters.Count) {
                $lobby = [int]$Matches[1]
                $start = $chapters[$lobby]
            }
            # The lobby waits for the players who are still in, not for one who left.
            $Players = $playing.Count
            Start-CoopServer
            foreach ($player in $playing) { $returns[$player] = 0; $clients[$player] = Start-Player $player; Start-Sleep -Seconds 3 }
            continue
        }
        foreach ($player in $order) {
            if ($clients.ContainsKey($player)) {
                $process = $clients[$player]
                $now = [DateTime]::UtcNow
                if (-not $process.HasExited) {
                    # Frozen: closed after 5 minutes, or after 30 seconds if the player holds BACK + START.
                    if (-not (Test-Frozen $process)) { $frozen.Remove($player); continue }
                    if (-not $frozen.ContainsKey($player)) { $frozen[$player] = $now; $held[$player] = 0 }
                    $pad = if ($player -le $padList.Count) { $padList[$player - 1] } else { -1 }
                    if (Test-JoinButtons $pad) { ++$held[$player] } else { $held[$player] = 0 }
                    $stuck = ($now - $frozen[$player]).TotalSeconds
                    if ($stuck -ge 300 -or ($stuck -ge 30 -and $held[$player] -ge 4)) {
                        Say "Player $player's window has not answered for $([int]$stuck) seconds: closing it." 'Yellow'
                        $held[$player] = 0
                        try { $process.Kill(); $process.WaitForExit() } catch { }
                    }
                    continue
                }
                # The game leaves left.txt when it was closed on purpose and rejoin.txt when it lost the
                # server. A crash, a hang or a killed process leaves neither.
                $profile = Join-Path $dataRoot "Player$player"
                $lost = Test-Path -LiteralPath (Join-Path $profile 'rejoin.txt')
                $dropped = $lost -or ($process.ExitCode -ne 0 -and -not (Test-Path -LiteralPath (Join-Path $profile 'left.txt')))
                if ($dropped -and -not (Test-CampaignComplete)) {
                    if (-not $gone.ContainsKey($player)) {
                        $gone[$player] = $now
                        if (($now - $born[$player]).TotalMinutes -ge 10) { $returns[$player] = 0 }
                        if ($returns[$player] -lt 3) { Say "Player $player dropped out (code $($process.ExitCode)). Bringing them back..." 'Yellow' }
                        # Never got in, and nobody else has been in for a while either: the server does not answer.
                        $playing = @($clients.Keys | Where-Object { -not $clients[$_].HasExited -and ($now - $born[$_]).TotalSeconds -gt 180 })
                        if ($lost -and $playing.Count -eq 0 -and ([IO.File]::ReadAllText((Join-Path $profile 'rejoin.txt')) -match 'connected 0')) {
                            Say 'The server does not answer.' 'Yellow'
                            try { $server.Kill(); $server.WaitForExit() } catch { }
                            break
                        }
                    }
                    if ($returns[$player] -lt 3) {
                        # The server keeps a crashed player's place for 30 seconds; a second copy would not fit in.
                        $wait = if ($lost) { 5 } else { 30 }
                        if (($now - $gone[$player]).TotalSeconds -ge $wait) { ++$returns[$player]; $clients[$player] = Start-Player $player }
                        continue
                    }
                    $clients.Remove($player)
                    Say "Player $player dropped out too often. Hold BACK + START on their pad for 2 seconds to try again." 'Yellow'
                } else {
                    $clients.Remove($player)
                    # The last one took "leave game": back to the main menu. Closing the window or quitting ends it all.
                    $note = Join-Path $profile 'left.txt'
                    $toMenu = [bool]$WaitForPid -and $clients.Count -eq 0 -and (Test-Path -LiteralPath $note) -and ([IO.File]::ReadAllText($note) -match 'menu 1')
                    Say "Player $player left. Hold BACK + START on their pad for 2 seconds to join again." 'Yellow'
                }
            } elseif ($clients.Count) {
                # Drop in again while the others play on.
                $pad = if ($player -le $padList.Count) { $padList[$player - 1] } else { -1 }
                if (Test-JoinButtons $pad) { ++$held[$player] } else { $held[$player] = 0 }
                if ($held[$player] -ge 4) {
                    $held[$player] = 0; $returns[$player] = 0
                    Say "Player $player joins again." 'Green'
                    $clients[$player] = Start-Player $player
                }
            }
        }
        if ($clients.Count -eq 0) { break }
        Start-Sleep -Milliseconds 500
    }
} catch {
    Say "ERROR: $($_.Exception.Message)" 'Red'
    $message = $_.Exception.Message
    Hide-Splash
    if (-not $env:SPLIT_NOPAUSE) {
        if ($WaitForPid) {
            # Started from the menu, this console is minimized: show the reason, then go back to the menu.
            try {
                Add-Type -AssemblyName System.Windows.Forms
                [void][System.Windows.Forms.MessageBox]::Show($message, 'Split-screen co-op could not start', 'OK', 'Error', 'Button1', 'DefaultDesktopOnly')
            } catch { }
            $toMenu = $true
        } else { $null = Read-Host 'Press Enter to close' }
    }
    exit 1
} finally {
    # No window may stay behind without its server (it would block the next start).
    if ($clients) { foreach ($process in @($clients.Values)) { if ($process -and -not $process.HasExited) { try { $process.Kill() } catch { } } } }
    if ($server -and -not $server.HasExited) { $server.Kill(); $server.WaitForExit() }
    Hide-Splash
    Hide-Backdrop
    # The campaign is over and the credits have rolled: back to the main menu (SPLITSCREEN CO-OP screen).
    if ($serverLog -and (Test-Path -LiteralPath $serverLog) -and (Select-String -LiteralPath $serverLog -Pattern 'COOP campaign complete' -Quiet)) {
        Say 'Campaign complete. Back to the menu.' 'Green'
        # The next campaign begins at the beginning, not at the last chapter.
        try { [IO.File]::WriteAllText((Join-Path $dataRoot 'progress.cfg'), "chapter 0`nlevel CoopIntro`n") } catch { }
        Start-MenuWindow
    } elseif ($toMenu) {
        Say 'Back to the menu.' 'Green'
        Start-MenuWindow
    }
}
