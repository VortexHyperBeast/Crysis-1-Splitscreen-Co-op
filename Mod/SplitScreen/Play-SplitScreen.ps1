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
    # Horizontal = stacked top/bottom, Vertical = side by side, Monitors = one per monitor, switched off for now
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
    # Started by Steam's PLAY button (PlaySplitScreen-Steam.cmd): no console, and it stays until the game is over,
    # so that Steam shows Crysis as running all the time.
    [switch]$Steam,
    # Started by the game's own Crysis.exe (Code/Start): exit code 10 = go on with the normal game,
    # 11 = something was wrong and the player has been told.
    [switch]$FromGame,
    # Switches the start through Steam's PLAY button on or off (PlaySplitScreen-Steam.cmd, double-clicked).
    [switch]$SteamSetup,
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

# One view per monitor is switched off until it can be tested on real monitors (kSeveralMonitors in
# SplitMenu.cpp is the other half). An old shortcut that asks for it starts on one monitor.
$severalMonitors = $false
if ($Layout -eq 'Monitors' -and -not $severalMonitors) { $Layout = 'Horizontal'; Say 'Several monitors are switched off for now: all views share one monitor.' 'Yellow' }

$chapters = @(
    @('Contact', 'CoopIntro', '-coop_island -coop_intro'), @('Recovery', 'CoopVillage', '-coop_village'),
    @('Relic', 'CoopRescue', '-coop_rescue'), @('Assault', 'CoopHarbor', '-coop_harbor'),
    @('Onslaught', 'CoopTank', '-coop_tank'), @('Awakening', 'CoopMine', '-coop_mine'),
    @('Core', 'CoopCore', '-coop_core'), @('Paradise', 'CoopIce', '-coop_ice'),
    @('Exodus', 'CoopSphere', '-coop_sphere'), @('Ascension', 'CoopAscension', '-coop_ascension'),
    @('Reckoning', 'CoopFleet', '-coop_fleet'))

# c1-launcher (ccomrade, https://github.com/ccomrade/c1-launcher) runs several
# copies of the game and provides the headless server. It comes in the mod's zip, with its
# author's permission: Crysis.exe as CrysisSplitScreen.exe, so the Steam one stays untouched.
# The level builder (CrysisCoop) writes UTF-8 text in Turkish; keep it in a log
# and show only our own English lines, so nothing appears garbled.
function Test-NormalWanted { return $script:splash -and $script:splash.Normal }
function Invoke-LevelBuilder {
    New-Item -ItemType Directory -Path $dataRoot -Force | Out-Null
    $log = Join-Path $dataRoot 'Levels.log'
    $ErrorActionPreference = 'Continue'  # stderr lines arrive as error records in Windows PowerShell
    $previous = [Console]::OutputEncoding
    try {
        [Console]::OutputEncoding = New-Object Text.UTF8Encoding($false)
        $builder = Join-Path $gameRoot 'Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe'
        # Its lines for programs (EmitProgress in CoopLevels.cpp): PLAN, MAP_START, MAP_STAGE, MAP_DONE, ERROR, ELEVATE.
        & $builder --game $gameRoot --progress 2>&1 | ForEach-Object {
            $line = "$_"
            if ($line -match '^MAP_START (\d+) (\d+) (\w+)') {
                $level = $Matches[3]; $step = [int]$Matches[1]; $total = [int]$Matches[2]
                $name = @($chapters | Where-Object { $_[1] -eq $level } | ForEach-Object { $_[0] }) + $level
                if ($script:splash) { $script:splash.Part = ($step - 1) / $total }
                Say "First start: building the co-op levels from your own game files. $($name[0]), $step of $total. This happens only once."
            } elseif ($line -match '^MAP_STAGE (\d+) (\d+) \w+ (\d)' -and $script:splash) {
                $script:splash.Part = ([int]$Matches[1] - 1 + [int]$Matches[3] / 4) / [int]$Matches[2]
            }
            # The next start builds what is missing.
            if (Test-NormalWanted) { Get-Process -Name CrysisCoopLevels -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue }
            $line
        } | Out-File -LiteralPath $log -Encoding utf8
        if (Test-NormalWanted) { return }
        $code = $LASTEXITCODE
        if ($code -eq 4) {
            # Asks for administrator rights by itself, without progress lines.
            Say 'Windows asks for permission to write into the Crysis folder. Building the co-op levels takes a few minutes...'
            & $builder --game $gameRoot 2>&1 | ForEach-Object { "$_" } | Out-File -LiteralPath $log -Encoding utf8 -Append
            $code = $LASTEXITCODE
        }
    } finally { [Console]::OutputEncoding = $previous; if ($script:splash) { $script:splash.Part = 0 } }
    if ($code -ne 0) { throw "Building the co-op levels failed (code $code). Details: $log" }
    Say 'Co-op levels ready.' 'Green'
}

function Test-C1Launcher {
    if (-not (Test-Path -LiteralPath (Join-Path $bin 'CrySystem.dll'))) { throw 'This Crysis has no 64-bit part (Bin64\CrySystem.dll is missing). The co-op needs Crysis 1.2.1 with its Bin64 folder. Let Steam check the game files, and make sure the mod was copied into the Crysis folder itself.' }
    foreach ($name in 'CrysisSplitScreen.exe', 'CrysisHeadlessServer.exe') {
        $path = Join-Path $bin $name
        if (-not (Test-Path -LiteralPath $path)) { throw "Bin64\$name is missing. Extract the whole mod zip into the Crysis folder again; if it disappears once more, your virus scanner removed it." }
        $bytes = [IO.File]::ReadAllBytes($path); $pe = [BitConverter]::ToInt32($bytes, 0x3C)
        if ([BitConverter]::ToUInt16($bytes, $pe + 4) -ne 0x8664) { throw "Bin64\$name is not the 64-bit one. Extract the mod zip into the Crysis folder again." }
    }
}

# Steam's PLAY button starts the mod once the launch options of Crysis hold the line of PlaySplitScreen-Steam.cmd.
# They live in Steam's localconfig.vdf, which Steam writes anew when it closes: it has to be closed for a change.
# Only that one value is touched. What stood there before is kept in steam.cfg and comes back when it is switched off.
$steamConfig = Join-Path $dataRoot 'steam.cfg'
$steamLine = '"' + (Join-Path $gameRoot 'PlaySplitScreen-Steam.cmd') + '" %command%'
if ($null -eq ('SplitVdf' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Text.RegularExpressions;
public static class SplitVdf
{
    static readonly string[] Apps = { "UserLocalConfigStore", "Software", "Valve", "Steam", "apps" };
    static string Unescape(string s) { return Regex.Replace(s, @"\\(.)", "$1", RegexOptions.Singleline); }
    static string Escape(string s) { return s.Replace("\\", "\\\\").Replace("\"", "\\\""); }
    // Where the launch options of the app are: valueStart/Length (inside the quotes), or where they can be put in.
    static bool Find(string text, string app, out int valueStart, out int valueLength, out int appInside, out int appsInside)
    {
        valueStart = valueLength = appInside = appsInside = -1;
        List<string> path = new List<string>();
        string key = null;
        int end = 0;
        foreach (Match m in Regex.Matches(text, "\"((?:[^\"\\\\]|\\\\.)*)\"|[{}]", RegexOptions.Singleline))
        {
            // Anything but white space between the pieces: not a file we understand.
            if (text.Substring(end, m.Index - end).Trim().Length > 0) return false;
            end = m.Index + m.Length;
            if (m.Value == "{")
            {
                if (key == null) return false;
                path.Add(key); key = null;
                if (Is(path, null)) appsInside = end;
                else if (Is(path, app)) appInside = end;
            }
            else if (m.Value == "}")
            {
                if (key != null || path.Count == 0) return false;
                path.RemoveAt(path.Count - 1);
            }
            else if (key == null) key = Unescape(m.Groups[1].Value);
            else
            {
                if (Is(path, app) && key.Equals("LaunchOptions", StringComparison.OrdinalIgnoreCase)) { valueStart = m.Groups[1].Index; valueLength = m.Groups[1].Length; }
                key = null;
            }
        }
        return path.Count == 0 && key == null && text.Substring(end).Trim().Length == 0 && appsInside >= 0;
    }
    static bool Is(List<string> path, string app)
    {
        if (path.Count != Apps.Length + (app == null ? 0 : 1)) return false;
        for (int i = 0; i < Apps.Length; ++i) if (!path[i].Equals(Apps[i], StringComparison.OrdinalIgnoreCase)) return false;
        return app == null || path[Apps.Length] == app;
    }
    // The launch options now, "" for none, null for a file that is not understood.
    public static string Get(string text, string app)
    {
        int value, length, inApp, inApps;
        if (!Find(text, app, out value, out length, out inApp, out inApps)) return null;
        return value < 0 ? "" : Unescape(text.Substring(value, length));
    }
    // The file with other launch options, everything else as it was.
    public static string Set(string text, string app, string options)
    {
        int value, length, inApp, inApps;
        if (!Find(text, app, out value, out length, out inApp, out inApps)) return null;
        string pair = "\n\t\t\t\t\t\t\"LaunchOptions\"\t\t\"" + Escape(options) + "\"";
        if (value >= 0) return text.Substring(0, value) + Escape(options) + text.Substring(value + length);
        if (inApp >= 0) return text.Insert(inApp, pair);
        return text.Insert(inApps, "\n\t\t\t\t\t\"" + app + "\"\n\t\t\t\t\t{" + pair + "\n\t\t\t\t\t}");
    }
}
'@
}

# Steam's settings file of whoever is signed in there, or nothing if this Crysis is not in a Steam library.
function Get-SteamFiles {
    if ($gameRoot -notmatch '\\steamapps\\common\\') { return $null }
    $steam = Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue
    if (-not $steam -or -not $steam.SteamPath) { return $null }
    $root = $steam.SteamPath -replace '/', '\'
    $user = 0
    $active = Get-ItemProperty 'HKCU:\Software\Valve\Steam\ActiveProcess' -ErrorAction SilentlyContinue
    if ($active -and $active.ActiveUser) { $user = [long]$active.ActiveUser }
    if (-not $user) {
        # Steam is closed: the last one who signed in.
        $logins = Join-Path $root 'config\loginusers.vdf'
        if (Test-Path -LiteralPath $logins) {
            foreach ($match in [regex]::Matches([IO.File]::ReadAllText($logins), '"(7656\d{13})"\s*\{([^}]*)\}')) {
                if ($match.Groups[2].Value -match '(?i)"MostRecent"\s*"1"') { $user = [long]$match.Groups[1].Value - 76561197960265728 }
            }
        }
    }
    if (-not $user) { return $null }
    $config = Join-Path $root "userdata\$user\config\localconfig.vdf"
    if (-not (Test-Path -LiteralPath $config)) { return $null }
    return [pscustomobject]@{ User = $user; Config = $config; Exe = (Join-Path $root 'steam.exe') }
}
# One byte = one character, so that nothing else in the file can change; our own text goes in as UTF-8.
$steamBytes = [Text.Encoding]::GetEncoding(28591)
function Get-SteamOptions($Files) {
    $value = [SplitVdf]::Get([IO.File]::ReadAllText($Files.Config, $steamBytes), '17300')
    if ($null -eq $value) { return $null }
    return [Text.Encoding]::UTF8.GetString($steamBytes.GetBytes($value))
}
function Test-SteamStart($Files) { $now = Get-SteamOptions $Files; return $now -and $now -eq $steamLine }

# Switches the start through Steam on or off. Steam is closed for it and opened again if it was running.
# Throws with the reason if it cannot be done; the file is then as it was.
function Set-SteamStart($Files, [bool]$On) {
    $running = [bool](Get-Process -Name steam -ErrorAction SilentlyContinue)
    if ($running) {
        $steam = Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue
        if ($steam.RunningAppID) { throw 'Steam is running a game. Close it first.' }
        Say 'Closing Steam for a moment...'
        Start-Process -FilePath $Files.Exe -ArgumentList '-shutdown'
        for ($i = 0; $i -lt 60 -and (Get-Process -Name steam -ErrorAction SilentlyContinue); ++$i) { Start-Sleep -Seconds 1 }
        if (Get-Process -Name steam -ErrorAction SilentlyContinue) { throw 'Steam did not close.' }
        Start-Sleep -Seconds 1
    }
    try {
        $now = Get-SteamOptions $Files
        if ($null -eq $now) { throw 'The settings file of Steam is not laid out as expected.' }
        $kept = @{}
        if (Test-Path -LiteralPath $steamConfig) { foreach ($line in [IO.File]::ReadAllLines($steamConfig)) { if ($line -match '^before (\d+) (.*)$') { $kept[$Matches[1]] = $Matches[2] } } }
        $ours = $now -match 'PlaySplitScreen-Steam\.cmd'
        if ($On) {
            if (-not $ours) { $kept["$($Files.User)"] = $now }
            $wanted = $steamLine
        } else {
            if (-not $ours) { return }   # somebody wrote something else there meanwhile: theirs
            $wanted = "$($kept["$($Files.User)"])"
        }
        [IO.File]::WriteAllLines($steamConfig, [string[]](@('asked 1') + @($kept.Keys | ForEach-Object { "before $_ $($kept[$_])" })))
        if ($wanted -eq $now) { return }
        $text = [SplitVdf]::Set([IO.File]::ReadAllText($Files.Config, $steamBytes), '17300', $steamBytes.GetString([Text.Encoding]::UTF8.GetBytes($wanted)))
        $new = "$($Files.Config).crysis-coop-new"
        [IO.File]::WriteAllText($new, $text, $steamBytes)
        # The file as it was stays beside it.
        [IO.File]::Replace($new, $Files.Config, "$($Files.Config).crysis-coop-backup")
        if ((Get-SteamOptions $Files) -ne $wanted) { throw 'The settings file of Steam could not be changed.' }
        Say "Steam's PLAY button: split-screen co-op $(if ($On) { 'on' } else { 'off' })." 'Green'
    } finally { if ($running) { Start-Process -FilePath $Files.Exe -ArgumentList '-silent' } }
}
function Ask-Steam([string]$Text) {
    Add-Type -AssemblyName System.Windows.Forms
    return [System.Windows.Forms.MessageBox]::Show($Text, 'Crysis split-screen co-op', 'YesNo', 'Question', 'Button1', 'DefaultDesktopOnly') -eq 'Yes'
}
if ($SteamSetup) {
    Add-Type -AssemblyName System.Windows.Forms
    $say = { param($text, $icon) [void][System.Windows.Forms.MessageBox]::Show($text, 'Crysis split-screen co-op', 'OK', $icon, 'Button1', 'DefaultDesktopOnly') }
    try {
        $files = Get-SteamFiles
        if (-not $files) { throw 'This Crysis is not in a Steam library, or nobody has signed in to Steam yet.' }
        $on = Test-SteamStart $files
        $question = if ($on) { "PLAY in Steam starts the split-screen co-op.`n`nSwitch it off, so that it starts the normal game again?" } else { 'Start the split-screen co-op with the PLAY button in Steam?' }
        if (Ask-Steam "$question`n`nSteam closes and opens once for it.") {
            Set-SteamStart $files (-not $on)
            & $say $(if ($on) { 'Done. PLAY in Steam starts the normal game again.' } else { 'Done. PLAY in Steam now starts the split-screen co-op.' }) 'Information'
        }
        exit 0
    } catch { & $say "Nothing was changed: $($_.Exception.Message)" 'Warning'; exit 1 }
}

# Real pixels, not Windows display scaling: this script and the game windows.
Add-Type -Namespace Split -Name Dpi -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll")] public static extern short GetAsyncKeyState(int key);'
[void][Split.Dpi]::SetProcessDPIAware()
function Set-HighDpiAware([string]$Exe) {
    $key = 'HKCU:\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers'
    if (-not (Test-Path $key)) { New-Item -Path $key -Force | Out-Null }
    Set-ItemProperty -Path $key -Name $Exe -Value '~ HIGHDPIAWARE'
}

# The monitors as they are right now, the main one first, in real pixels. Asked from the display driver:
# the list of Windows Forms can be old after a change, and is off when the display scaling changed with it.
function Get-Screens {
    if ($null -eq $script:displayApi) {
        try {
            Add-Type -ErrorAction Stop -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class SplitDisplay
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct Device
    {
        public int Size;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Name;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Text;
        public int Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Id;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Key;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct Mode
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Name;
        public short SpecVersion, DriverVersion, Size, DriverExtra;
        public int Fields, X, Y, Orientation, FixedOutput;
        public short Color, Duplex, YResolution, TTOption, Collate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Form;
        public short LogPixels;
        public int BitsPerPel, Width, Height, Flags, Frequency, IcmMethod, IcmIntent, MediaType, DitherType, Reserved1, Reserved2, PanningWidth, PanningHeight;
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool EnumDisplayDevicesW(string device, int index, ref Device info, int flags);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool EnumDisplaySettingsW(string device, int mode, ref Mode info);
    // x, y, width, height, 1 = main monitor
    public static int[][] All()
    {
        List<int[]> found = new List<int[]>();
        for (int i = 0; ; ++i)
        {
            Device device = new Device();
            device.Size = Marshal.SizeOf(typeof(Device));
            if (!EnumDisplayDevicesW(null, i, ref device, 0)) break;
            if ((device.Flags & 1) == 0) continue;   // not part of the desktop
            Mode mode = new Mode();
            mode.Size = (short)Marshal.SizeOf(typeof(Mode));
            if (EnumDisplaySettingsW(device.Name, -1, ref mode) && mode.Width > 0 && mode.Height > 0)
                found.Add(new int[] { mode.X, mode.Y, mode.Width, mode.Height, (device.Flags & 4) != 0 ? 1 : 0 });
        }
        return found.ToArray();
    }
}
'@
            $script:displayApi = $true
        } catch { $script:displayApi = $false }
    }
    $found = @()
    if ($script:displayApi) { try { $found = @([SplitDisplay]::All() | ForEach-Object { New-Screen $_[0] $_[1] $_[2] $_[3] ([bool]$_[4]) }) } catch { $found = @() } }
    if (-not $found.Count) {
        Add-Type -AssemblyName System.Windows.Forms
        $found = @([System.Windows.Forms.Screen]::AllScreens | ForEach-Object { New-Screen $_.Bounds.X $_.Bounds.Y $_.Bounds.Width $_.Bounds.Height $_.Primary })
    }
    return $found | Sort-Object { -not $_.Primary }, { $_.Bounds.X }, { $_.Bounds.Y }
}
function New-Screen([int]$X, [int]$Y, [int]$Width, [int]$Height, [bool]$Primary) {
    return [pscustomobject]@{ Primary = $Primary; Bounds = [pscustomobject]@{ X = $X; Y = $Y; Width = $Width; Height = $Height; Right = $X + $Width; Bottom = $Y + $Height } }
}
$displayApi = $null

# The one monitor that all views share.
function Get-SharedScreen {
    $screens = @(Get-Screens)
    if ($Monitor -gt 0 -and $Monitor -lt $screens.Count) { return $screens[$Monitor] }
    return $screens[0]
}

function Get-ScreenKey { $b = (Get-SharedScreen).Bounds; return "$($b.Width)x$($b.Height) at $($b.X),$($b.Y)" }

# One view for each of the players who are in, in order.
function Get-Regions([int]$Players = $script:Players) {
    $screens = @(Get-Screens)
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
    $b = (Get-SharedScreen).Bounds
    if ($Players -eq 1) { return , @($b.X, $b.Y, $b.Width, $b.Height) }
    # The shape of the monitor decides (CSplitMenu::PlayerRect draws the same): an upright one is cut into
    # rows only, and three players on a very wide one (32:9) sit side by side.
    if ($b.Height -gt $b.Width) {
        return @(0..($Players - 1) | ForEach-Object {
            $top = [int][Math]::Floor($b.Height * $_ / $Players)
            , @($b.X, ($b.Y + $top), $b.Width, ([int][Math]::Floor($b.Height * ($_ + 1) / $Players) - $top)) })
    }
    if ($Players -eq 3 -and $b.Width -ge 3 * $b.Height) {
        return @(0..2 | ForEach-Object {
            $left = [int][Math]::Floor($b.Width * $_ / 3)
            , @(($b.X + $left), $b.Y, ([int][Math]::Floor($b.Width * ($_ + 1) / 3) - $left), $b.Height) })
    }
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

# The main menu, full screen, in player 1's profile; its button, F2 or BACK + START opens SPLITSCREEN CO-OP.
function Start-MenuWindow([string]$Extra) {
    $b = @(Get-Screens)[0].Bounds
    Say "Main menu at $($b.Width)x$($b.Height)."
    $profile = Join-Path $dataRoot 'Player1'
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    Reset-MenuFullscreen $profile
    $menuArgs = @('-root', ('"' + $profile + '"'), '-mod', 'CrysisCoop', '-dx10', '-userpath', ('"' + $profile + '"'), '-logfile', 'Menu.log',
        '+r_Fullscreen', '1', '+r_Width', "$($b.Width)", '+r_Height', "$($b.Height)", '+g_startFirstTime', '0')
    if ($TestHelpers) { $menuArgs += '-split_test' }
    if ($Extra) { $menuArgs += ($Extra -split ' ') }
    Start-Process -FilePath (Join-Path $bin 'CrysisSplitScreen.exe') -ArgumentList $menuArgs -WorkingDirectory $gameRoot -PassThru
}

# Steam counts Crysis as running for as long as what it started runs: stay until the menu, the launcher
# that the menu starts and all game windows are gone.
function Wait-GameOver {
    $quiet = 0
    while ($quiet -lt 3) {
        Start-Sleep -Seconds 3
        if (Get-Process -Name CrysisSplitScreen, CrysisHeadlessServer -ErrorAction SilentlyContinue) { $quiet = 0; continue }
        $launchers = @(Get-CimInstance Win32_Process -Filter "Name = 'powershell.exe'" -ErrorAction SilentlyContinue |
            Where-Object { $_.ProcessId -ne $PID -and "$($_.CommandLine)" -match 'Play-SplitScreen\.ps1.*-WaitForPid' })
        if ($launchers.Count) { $quiet = 0 } else { ++$quiet }
    }
}

# Started from the menu: a dark screen with what is going on, instead of the bare desktop, until the
# players' windows are there. It has a thread of its own, so it keeps drawing while the script waits.
$splash = $null
function Show-Splash {
    if ((-not $WaitForPid -and -not $Steam) -or $script:splash) { return }
    try {
        # Part = how much of the levels is built (0 = no bar). Keys = SHIFT asks for the normal game (Normal).
        $state = [hashtable]::Synchronized(@{ Text = ''; Close = $false; Part = 0.0; Keys = [bool]$FromGame; Normal = $false })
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
            $hint = & $add ([single]($form.Height / 60)) ([System.Drawing.Color]::Gray) 0.93
            $back = New-Object System.Windows.Forms.Panel
            $back.BackColor = [System.Drawing.Color]::FromArgb(30, 38, 34)
            $back.SetBounds([int]($form.Width * 0.3), [int]($form.Height * 0.6), [int]($form.Width * 0.4), [int][Math]::Max(4, $form.Height / 140))
            $bar = New-Object System.Windows.Forms.Panel
            $bar.BackColor = [System.Drawing.Color]::FromArgb(158, 219, 122)
            $bar.SetBounds(0, 0, 0, $back.Height)
            $back.Controls.Add($bar); $back.Visible = $false
            $form.Controls.Add($back)
            $timer = New-Object System.Windows.Forms.Timer
            $timer.Interval = 100
            $timer.Add_Tick({
                if ($state.Close) { $form.Close(); return }
                if ($line.Text -ne $state.Text) { $line.Text = $state.Text }
                $wide = [int]($back.Width * $state.Part)
                if ($bar.Width -ne $wide) { $bar.Width = $wide; $back.Visible = $wide -gt 0 }
                if ($state.Keys -and -not $state.Normal -and ([Split.Dpi]::GetAsyncKeyState(0x10) -band 0x8000)) { $state.Normal = $true }
                $say = if ($state.Normal) { 'The normal Crysis starts.' } elseif ($state.Keys) { 'For the normal Crysis, press SHIFT now, or hold it while you press PLAY.' } else { '' }
                if ($hint.Text -ne $say) { $hint.Text = $say }
                # It lies behind the views: no strip of desktop beside them after a change of resolution.
                $now = [System.Windows.Forms.SystemInformation]::PrimaryMonitorSize
                if ($form.Size -ne $now) { $form.Bounds = New-Object System.Drawing.Rectangle(0, 0, $now.Width, $now.Height) }
            })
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
    $bare = @(Get-Screens | ForEach-Object { $_.Bounds } | Where-Object {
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
            $form.SetBounds($state.Bounds.X, $state.Bounds.Y, $state.Bounds.Width, $state.Bounds.Height)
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

# The pads, read 60 times a second by a thread of its own: a tap on START is shorter than one round
# of the main loop. Every START press waits in Started until the loop takes it.
function Start-PadWatch {
    if ($null -ne ('SplitPads' -as [type])) { return }
    try {
        Add-Type -ErrorAction Stop -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Threading;
public static class SplitPads
{
    [DllImport("xinput1_4.dll", EntryPoint = "XInputGetState")] static extern int Get14(int user, byte[] state);
    [DllImport("xinput1_3.dll", EntryPoint = "XInputGetState")] static extern int Get13(int user, byte[] state);
    [DllImport("xinput9_1_0.dll", EntryPoint = "XInputGetState")] static extern int Get91(int user, byte[] state);
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    static int version = -1;
    static readonly int[] started = new int[4];
    static readonly long[] lastSeen = new long[4];
    static readonly bool[] on = new bool[4];
    static int joinKey;
    static int Read(int user, byte[] state)
    {
        switch (version) { case 0: return Get14(user, state); case 1: return Get13(user, state); default: return Get91(user, state); }
    }
    public static bool Start()
    {
        byte[] state = new byte[16];
        for (version = 0; version < 3; ++version) { try { Read(0, state); break; } catch (Exception) { } }
        if (version == 3) return false;
        Thread thread = new Thread(Watch);
        thread.IsBackground = true;
        thread.Start();
        return true;
    }
    static void Watch()
    {
        byte[] state = new byte[16];
        bool[] down = { true, true, true, true };   // held since before does not count
        int[] wait = new int[4];
        bool keyDown = true;
        while (true)
        {
            for (int i = 0; i < 4; ++i)
            {
                // Asking for a pad that is not there takes long: twice a second is enough.
                if (!on[i] && wait[i]-- > 0) continue;
                if (Read(i, state) != 0) { on[i] = false; down[i] = true; wait[i] = 30; continue; }
                on[i] = true;
                Interlocked.Exchange(ref lastSeen[i], DateTime.UtcNow.Ticks);
                bool start = (state[4] & 0x10) != 0;
                if (start && !down[i]) Interlocked.Exchange(ref started[i], 1);
                down[i] = start;
            }
            bool key = (GetAsyncKeyState(0x71) & 0x8000) != 0;   // F2
            if (key && !keyDown) Interlocked.Exchange(ref joinKey, 1);
            keyDown = key;
            Thread.Sleep(15);
        }
    }
    public static bool TakeStart(int pad) { return Interlocked.Exchange(ref started[pad], 0) != 0; }
    public static bool TakeKey() { return Interlocked.Exchange(ref joinKey, 0) != 0; }
    public static bool IsOn(int pad) { return on[pad]; }
    public static double SecondsOff(int pad)
    {
        if (on[pad]) return 0;
        long seen = Interlocked.Read(ref lastSeen[pad]);
        return seen == 0 ? 1e6 : (DateTime.UtcNow.Ticks - seen) / 1e7;
    }
}
'@
        $script:padWatch = [SplitPads]::Start()
    } catch { $script:padWatch = $false; Say "Pads cannot be watched: $($_.Exception.Message)" 'Yellow' }
}
$padWatch = $false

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

# Files from a downloaded zip carry a mark, and Windows would ask about each program that has it.
try {
    @(Get-ChildItem -LiteralPath (Join-Path $gameRoot 'Mods\CrysisCoop\Bin64'), $PSScriptRoot -File) + @(Get-Item (Join-Path $bin 'CrysisSplitScreen.exe'), (Join-Path $bin 'CrysisHeadlessServer.exe')) | Unblock-File
} catch { }

$server = $null
$toMenu = $false
Show-Splash
if (@($PSBoundParameters.Keys | Where-Object { $_ -notin 'TestHelpers', 'Steam', 'FromGame' }).Count -eq 0) { $Menu = $true }
try {
    if ($WaitForPid) { try { Wait-Process -Id $WaitForPid -Timeout 60 -ErrorAction Stop } catch { } }
    if ($Menu) {
        Test-C1Launcher
        Set-HighDpiAware (Join-Path $bin 'CrysisSplitScreen.exe')
        Say 'Checking the co-op levels (the first start builds them from your game files and can take a few minutes)...'
        Invoke-LevelBuilder
        if (Test-NormalWanted) { Say 'The normal Crysis was asked for.'; exit 10 }
        if ($script:splash) { $script:splash.Keys = $false }
        $window = Start-MenuWindow $ExtraArgs
        Say 'Game started. SPLITSCREEN CO-OP is the big button on the right of the main menu (or F2, or BACK + START).' 'Green'
        if ($Steam) {
            for ($i = 0; $i -lt 60 -and -not $window.HasExited -and $window.MainWindowHandle -eq [IntPtr]::Zero; ++$i) { Start-Sleep -Milliseconds 500; $window.Refresh() }
            Hide-Splash
            Wait-GameOver
            Say 'The game is over.'
        }
        exit 0
    }
    # On a very wide monitor two views side by side have the better shape, unless a layout was asked for.
    $shared = (Get-SharedScreen).Bounds
    if (-not $PSBoundParameters.ContainsKey('Layout') -and $shared.Width -ge 2.1 * $shared.Height) { $Layout = 'Vertical' }
    Say "Screen: $($shared.Width)x$($shared.Height)"
    Say "Crysis split-screen co-op: $Players players, layout $Layout, chapter $Chapter" 'Cyan'
    Stop-OrphanServer
    if (Get-Process -Name CrysisSplitScreen, CrysisHeadlessServer -ErrorAction SilentlyContinue) { throw 'A split-screen game is already running. Close it first.' }
    if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP port $Port is in use." }
    $start = $chapters | Where-Object { $_[0] -eq $Chapter -or $_[1] -eq $Chapter } | Select-Object -First 1
    if (-not $start) { $n = 0; if ([int]::TryParse($Chapter, [ref]$n) -and $n -ge 1 -and $n -le $chapters.Count) { $start = $chapters[$n - 1] } }
    if (-not $start) { throw "Unknown chapter '$Chapter'. Use 1-11 or a name like Contact." }
    $lobby = [array]::IndexOf($chapters, $start)
    $padList = if ($Pads) { @($Pads -split '[,; ]+' | Where-Object { $_ -ne '' } | ForEach-Object { $n = 0; if ([int]::TryParse($_, [ref]$n) -and $n -ge 0 -and $n -le 3) { $n } else { -1 } }) } else { @(0..($Players - 1)) }
    # Alone on a PC with one monitor: whoever drops in later shares that one.
    if ($Layout -eq 'Monitors' -and $Players -eq 1) {
        if (@(Get-Screens).Count -lt 2) { $Layout = 'Horizontal' }
    }
    # One entry for each of the four possible players, -1 = no pad.
    $padList = [int[]]@(0..3 | ForEach-Object { if ($_ -lt $padList.Count) { $padList[$_] } else { -1 } })
    for ($i = $Players; $i -lt 4; ++$i) { $padList[$i] = -1 }
    $placed = @{}
    foreach ($entry in @($TestRects -split ';' | Where-Object { $_.Trim() })) {
        if ($entry -notmatch '^\s*([1-4])=(-?\d+),(-?\d+),(\d+),(\d+)\s*$') { throw "TestRects: '$entry' is not player=x,y,width,height." }
        $placed[[int]$Matches[1]] = @([int]$Matches[2], [int]$Matches[3], [int]$Matches[4], [int]$Matches[5])
    }
    # The part of the screen of each of these players (numbers), the lowest number first.
    function Get-Views([int[]]$Team) {
        $regions = @(Get-Regions $Team.Count)
        $views = @{}
        $i = 0
        foreach ($player in @($Team | Sort-Object)) { $views[$player] = if ($placed.ContainsKey($player)) { $placed[$player] } else { $regions[$i] }; ++$i }
        return $views
    }
    # Cutscenes play once per monitor: the first player on each monitor's window covers it
    # while the scene runs (the others stay behind it), then the split comes back. Not on an
    # upright monitor: a view that high and narrow would show only the middle third of the scene.
    # Nothing for a player who does not cover one.
    function Get-Cinema([int]$player, [hashtable]$views) {
        $screens = @(Get-Screens)
        # The monitor with the middle of the view, else the main one.
        $monitorOf = { param($r)
            $x = $r[0] + $r[2] / 2; $y = $r[1] + $r[3] / 2
            for ($i = 0; $i -lt $screens.Count; ++$i) { $s = $screens[$i].Bounds; if ($x -ge $s.X -and $x -lt $s.Right -and $y -ge $s.Y -and $y -lt $s.Bottom) { return $i } }
            return 0 }
        $r = $views[$player]
        $index = & $monitorOf $r
        $bounds = $screens[$index].Bounds
        foreach ($other in $views.Keys) { if ($other -lt $player -and (& $monitorOf $views[$other]) -eq $index) { return $null } }
        if ($bounds.Height -gt $bounds.Width -or ($bounds.Width -eq $r[2] -and $bounds.Height -eq $r[3])) { return $null }
        return , @($bounds.X, $bounds.Y, $bounds.Width, $bounds.Height)
    }
    # session.cfg tells the running windows and the server who plays where with which pad
    # (UpdateTeam in Code/SplitScreen.cpp reads it five times a second).
    $sessionFile = Join-Path $dataRoot 'session.cfg'
    $sequence = 0
    $lastPads = ''; $padsSince = 0   # the pads as last written, and since which sequence number
    function Write-Session([hashtable]$views, [int]$joining) {
        ++$script:sequence
        if (($padList -join ',') -ne $script:lastPads) { $script:lastPads = $padList -join ','; $script:padsSince = $script:sequence }
        $connected = 0
        if ($padWatch) { foreach ($pad in 0..3) { if ([SplitPads]::IsOn($pad)) { $connected = $connected -bor (1 -shl $pad) } } }
        $sound = if ($SoundPlayer1Only -and $views.Count) { [int]($views.Keys | Sort-Object | Select-Object -First 1) } else { 0 }
        $lines = @("session $PID", "seq $sequence", "keyboard $KeyboardPlayer", "layout $([array]::IndexOf(@('Horizontal', 'Vertical', 'Monitors'), $Layout))",
            "joining $joining", "sound $sound", "connected $connected")
        foreach ($player in 1..4) {
            if (-not $views.ContainsKey($player)) { $lines += "p$player 0 -1 0 0 0 0 0 0 0 0"; continue }
            $cinema = Get-Cinema $player $views
            if (-not $cinema) { $cinema = @(0, 0, 0, 0) }
            $lines += "p$player 1 $($padList[$player - 1]) $($views[$player] -join ' ') $($cinema -join ' ')"
        }
        $lines += "end $sequence"
        for ($try = 0; $try -lt 20; ++$try) {
            try { [IO.File]::WriteAllText($sessionFile, ($lines -join "`n") + "`n"); return } catch { Start-Sleep -Milliseconds 25 }
        }
        Say 'session.cfg could not be written.' 'Yellow'
    }
    # What a window asked for on its SPLITSCREEN CO-OP page: other pads, or the other two-player layout.
    # A refused one is followed by a new session file, so that the page shows how things are now.
    function Read-Request([int]$player, [int[]]$team) {
        $file = Join-Path (Join-Path $dataRoot "Player$player") 'request.txt'
        if (-not (Test-Path -LiteralPath $file)) { return }
        try { $text = [IO.File]::ReadAllText($file).Trim() } catch { return }
        if ($text -notmatch ' end$') { return }   # still being written
        Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
        if ($text -match '^layout (Horizontal|Vertical) end$') {
            if ($Layout -ne 'Monitors') { $script:Layout = $Matches[1]; Say "Player $player changed the screen to $Layout." }
            return
        }
        if ($text -notmatch '^pads ([0-3x]) ([0-3x]) ([0-3x]) ([0-3x]) seq (\d+) end$') { Say "Player ${player}: request not understood: $text" 'Yellow'; return }
        # Made on a page that did not know the latest change yet (somebody joined, took over a pad or swapped
        # at the same moment): it would undo that change.
        $stale = [int]$Matches[5] -lt $script:padsSince -or ($padList -join ',') -ne $script:lastPads
        $wanted = @(1..4 | ForEach-Object { if ($Matches[$_] -eq 'x') { -1 } else { [int]$Matches[$_] } })
        $given = @($team | ForEach-Object { $wanted[$_ - 1] } | Where-Object { $_ -ge 0 })
        # Everyone who plays keeps something to play with, and no pad plays two views.
        $bare = @($team | Where-Object { $wanted[$_ - 1] -lt 0 -and $_ -ne $KeyboardPlayer -and $padList[$_ - 1] -ge 0 })
        # The pad of a player whose window is just opening is not free, although nobody shows it yet.
        $coming = @($joining.Keys | Where-Object { $given -contains $padList[$_ - 1] })
        if ($stale -or $bare.Count -or $coming.Count -or @($given | Select-Object -Unique).Count -ne $given.Count) {
            Say "Player ${player}: request refused$(if ($stale) { ' (the pads had just changed)' }): $text" 'Yellow'
            $script:lastSignature = ''
            return
        }
        foreach ($other in 1..4) {
            if ($team -contains $other) { $padList[$other - 1] = $wanted[$other - 1] }
            elseif ($given -contains $padList[$other - 1]) { $padList[$other - 1] = -1 }
        }
        Say "Player $player moved the pads: $($padList -join ',')"
    }

    Test-C1Launcher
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
        @('-coop_lobby', "$lobby", '-coop_difficulty', "$Difficulty", '-split_players', "$Players", '-split_session', "$PID", '-userpath', ('"' + $serverRoot + '"'), '-logfile', 'CoopServer.log',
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
        $team = @(@($clients.Keys) + $starting + $player | Select-Object -Unique)
        $views = Get-Views $team
        $r = $views[$player]
        $pad = $padList[$player - 1]
        $profile = Join-Path $dataRoot "Player$player"
        New-Item -ItemType Directory -Path $profile -Force | Out-Null
        Keep-Log (Join-Path $profile "Player$player.log")
        # The r in front of a rectangle: a monitor left of the main one starts at a negative x, and
        # the game would take "-1440,..." for the next switch.
        # -root puts the player's log and settings in their own folder, as the server's.
        $launchArgs = @('-root', ('"' + $profile + '"'), '-mod', 'CrysisCoop', '-dx10', '-userpath', ('"' + $profile + '"'), '-logfile', "Player$player.log",
            '-split_player', "$player", '-split_session', "$PID", '-split_rect', ('r{0},{1},{2},{3}' -f $r[0], $r[1], $r[2], $r[3]))
        if ($pad -ge 0) { $launchArgs += @('-split_pad', "$pad") }
        $launchArgs += @('-split_subtitles', "$Subtitles")
        if ($TeammateTags) { $launchArgs += @('-split_tags', '1') }
        foreach ($note in 'rejoin.txt', 'left.txt', 'request.txt') { Remove-Item -LiteralPath (Join-Path $profile $note) -ErrorAction SilentlyContinue }
        $cinema = Get-Cinema $player $views
        if ($cinema) { $launchArgs += @('-split_cinema', ('r{0},{1},{2},{3}' -f $cinema[0], $cinema[1], $cinema[2], $cinema[3])) }
        if ($player -eq $KeyboardPlayer) { $launchArgs += @('-split_kbm', '1') }
        if ($SoundPlayer1Only -and $player -ne ($team | Sort-Object | Select-Object -First 1)) { $launchArgs += @('-split_mute', '1') }
        $launchArgs += @('+r_Fullscreen', '0', '+r_Width', "$($r[2])", '+r_Height', "$($r[3])", '+g_startFirstTime', '0')
        if ($player -ne 1) { $launchArgs += @(Get-MenuGraphics) }
        # Four copies of the game fill 12 GB: medium textures (each view is a quarter of the screen) save memory.
        if ($team.Count -ge 4) { $launchArgs += @('+sys_spec_Texture', '2') }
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
    # Players whose window is being opened in a running game, and until when to wait for it.
    $joining = @{}
    $starting = @()   # everyone, while the first windows are being opened
    $clients = @{}; $returns = @{}; $held = @{}
    # Opens a window for one more player. The others make room once it is there (end of the main loop).
    function Add-Player([int]$player) {
        $returns[$player] = 0; $held[$player] = 0
        # A window that cannot be opened must not end the game for the others.
        try { $clients[$player] = Start-Player $player } catch { Say "Player $player could not join: $($_.Exception.Message)" 'Yellow'; return }
        $joining[$player] = [DateTime]::UtcNow.AddSeconds(30)
    }
    # START on a pad that nobody plays with: a player whose own pad is gone gets it, else a new player joins.
    function Join-Pad([int]$pad) {
        foreach ($player in @($clients.Keys)) { if ($padList[$player - 1] -eq $pad) { return } }
        foreach ($player in @($clients.Keys | Sort-Object)) {
            $own = $padList[$player - 1]
            if ($player -ne $KeyboardPlayer -and -not $joining.ContainsKey($player) -and ($own -lt 0 -or [SplitPads]::SecondsOff($own) -gt 2)) {
                foreach ($other in 1..4) { if ($padList[$other - 1] -eq $pad) { $padList[$other - 1] = -1 } }
                $padList[$player - 1] = $pad
                Say "Pad $($pad + 1) takes over player $player, whose own pad is off." 'Green'
                return
            }
        }
        # Their old place first, then one that nobody had yet, then the lowest one; the keyboard player's last.
        $free = @(1..4 | Where-Object { -not $clients.ContainsKey($_) } |
            Sort-Object { $padList[$_ - 1] -ne $pad }, { $_ -eq $KeyboardPlayer }, { $returns.ContainsKey($_) }, { $_ })
        if (-not $free.Count) { return }
        $player = [int]$free[0]
        foreach ($other in 1..4) { if ($padList[$other - 1] -eq $pad) { $padList[$other - 1] = -1 } }
        $padList[$player - 1] = $pad
        Say "Pad $($pad + 1) pressed START: player $player joins." 'Green'
        Add-Player $player
    }
    Start-PadWatch
    # The dark screen from the start stays behind the views, so that the desktop never shows while they move.
    $team = [int[]]@(1..$Players)
    Write-Session (Get-Views $team) 0
    Start-CoopServer
    Say 'Server ready, starting the players...' 'Cyan'
    Show-Backdrop @((Get-Views $team).Values)
    # The keyboard player starts last so their window ends up in front.
    $order = @($team | Sort-Object { $_ -eq $KeyboardPlayer })
    $starting = $order
    foreach ($player in $order) {
        $clients[$player] = Start-Player $player
        $returns[$player] = 0; $held[$player] = 0
        Start-Sleep -Seconds 3
    }
    Say 'All players started. The chapter begins once everyone has loaded.' 'Green'
    Say 'Keep this window open: closing every game window stops the server.'
    $recoveries = 0
    $recoveredAt = [DateTime]::UtcNow
    $starting = @()
    $lastSignature = ''
    # The resolution the views are cut for, and one that was just seen for the first time.
    $screenNow = $screenSeen = (Get-ScreenKey)
    while ($true) {
        if ($server.HasExited) {
            # The server stopped under the players: start it again at the chapter they had reached.
            # A long session may lose the server now and then; twice within 10 minutes of a start is a real fault.
            if (([DateTime]::UtcNow - $recoveredAt).TotalMinutes -ge 10) { $recoveries = 0 }
            if ($recoveries -ge 2 -or $clients.Count -eq 0 -or (Test-CampaignComplete)) { Say 'The server closed.' 'Yellow'; break }
            ++$recoveries
            $recoveredAt = [DateTime]::UtcNow
            Show-Splash
            Say "The server stopped (code $($server.ExitCode)). Starting it again..." 'Yellow'
            # Who chose to leave in the same moment stays out.
            foreach ($player in @($clients.Keys)) {
                if ($clients[$player].HasExited -and (Test-Path -LiteralPath (Join-Path $dataRoot "Player$player\left.txt"))) { $clients.Remove($player) }
            }
            if ($clients.Count -eq 0) { Say 'The server closed.' 'Yellow'; break }
            $playing = @(1..4 | Where-Object { $clients.ContainsKey($_) } | Sort-Object { $_ -eq $KeyboardPlayer })
            # A window may close by itself between the question and the kill: no reason to give up.
            foreach ($player in $playing) { try { if (-not $clients[$player].HasExited) { $clients[$player].Kill(); $clients[$player].WaitForExit() } } catch { } }
            $progress = Join-Path $dataRoot 'progress.cfg'
            if ((Test-Path -LiteralPath $progress) -and ([IO.File]::ReadAllText($progress) -match '(?m)^chapter (\d+)') -and [int]$Matches[1] -lt $chapters.Count) {
                $lobby = [int]$Matches[1]
                $start = $chapters[$lobby]
            }
            # The lobby waits for the players who are still in, not for one who left.
            $Players = $playing.Count
            $joining.Clear()
            Write-Session (Get-Views ([int[]]$playing)) 0
            Start-CoopServer
            foreach ($player in $playing) { $returns[$player] = 0; $clients[$player] = Start-Player $player; Start-Sleep -Seconds 3 }
            continue
        }
        foreach ($player in 1..4) {
            if ($clients.ContainsKey($player)) {
                $process = $clients[$player]
                $now = [DateTime]::UtcNow
                if (-not $process.HasExited) {
                    # Frozen: closed after 5 minutes, or after 30 seconds if the player holds BACK + START.
                    if (-not (Test-Frozen $process)) { $frozen.Remove($player); continue }
                    if (-not $frozen.ContainsKey($player)) { $frozen[$player] = $now; $held[$player] = 0 }
                    $pad = $padList[$player - 1]
                    if (Test-JoinButtons $pad) { ++$held[$player] } else { $held[$player] = 0 }
                    $stuck = ($now - $frozen[$player]).TotalSeconds
                    if ($stuck -ge 300 -or ($stuck -ge 30 -and $held[$player] -ge 8)) {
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
                        if (($now - $gone[$player]).TotalSeconds -ge $wait) {
                            ++$returns[$player]
                            # As in Add-Player: the others play on. Tried again after another wait.
                            try { $clients[$player] = Start-Player $player } catch { $gone[$player] = $now; Say "Player $player could not come back: $($_.Exception.Message)" 'Yellow' }
                        }
                        continue
                    }
                    $clients.Remove($player)
                    Say "Player $player dropped out too often. START on their pad tries again." 'Yellow'
                } else {
                    $clients.Remove($player)
                    # The last one took "leave game": back to the main menu. Closing the window or quitting ends it all.
                    $note = Join-Path $profile 'left.txt'
                    $toMenu = [bool]$WaitForPid -and $clients.Count -eq 0 -and (Test-Path -LiteralPath $note) -and ([IO.File]::ReadAllText($note) -match 'menu 1')
                    Say "Player $player left. $(if ($padList[$player - 1] -ge 0) { 'START on their pad' } else { 'F2' }) joins again." 'Yellow'
                }
            }
        }
        if ($clients.Count -eq 0) { break }
        # Drop in while the others play on: START on a free pad, F2 for a keyboard player who left.
        if ($padWatch) {
            # Not once the campaign is over: START skips the credits, and the windows then close one after another.
            $wantIn = @(0..3 | Where-Object { [SplitPads]::TakeStart($_) } | Where-Object { $pad = $_; -not @($clients.Keys | Where-Object { $padList[$_ - 1] -eq $pad }).Count })
            $keyIn = [SplitPads]::TakeKey() -and $KeyboardPlayer -and -not $clients.ContainsKey($KeyboardPlayer)
            if (($wantIn.Count -or $keyIn) -and (Test-CampaignComplete)) { $wantIn = @(); $keyIn = $false }
            foreach ($pad in $wantIn) { Join-Pad $pad }
            if ($keyIn -and -not $clients.ContainsKey($KeyboardPlayer)) {
                Say "F2: player $KeyboardPlayer joins again." 'Green'
                Add-Player $KeyboardPlayer
            }
        }
        # A new window counts once it is on the screen; until then the others keep their views.
        foreach ($player in @($joining.Keys)) {
            $process = $clients[$player]
            if ($process) { $process.Refresh() }
            if (-not $process -or $process.HasExited -or $process.MainWindowHandle -ne [IntPtr]::Zero -or [DateTime]::UtcNow -gt $joining[$player]) { $joining.Remove($player) }
        }
        $team = [int[]]@($clients.Keys | Where-Object { -not $joining.ContainsKey($_) } | Sort-Object)
        foreach ($player in $team) { Read-Request $player $team }
        # Another resolution, a turned or a different monitor: new views, once it has stayed that way for a moment.
        $key = Get-ScreenKey
        if ($key -ne $screenNow -and $key -eq $screenSeen) { $screenNow = $key; Say "The screen changed: $key. The views are cut anew." 'Cyan' }
        $screenSeen = $key
        # Anything new for the windows: players, pads, layout, a pad switched on or off, the screen.
        $coming = [int](@($joining.Keys | Sort-Object) + 0)[0]
        $signature = "$team|$coming|$($padList -join ',')|$Layout|$screenNow|" + $(if ($padWatch) { @(0..3 | ForEach-Object { [SplitPads]::IsOn($_) }) -join ',' })
        if ($team.Count -and $signature -ne $lastSignature) {
            $lastSignature = $signature
            Write-Session (Get-Views $team) $coming
        }
        Start-Sleep -Milliseconds 250
    }
} catch {
    Say "ERROR: $($_.Exception.Message)" 'Red'
    $message = $_.Exception.Message
    Hide-Splash
    if (-not $env:SPLIT_NOPAUSE) {
        if ($WaitForPid -or $Steam) {
            # Started from the menu or by Steam, this console is minimized: show the reason, then go back to the menu.
            try {
                Add-Type -AssemblyName System.Windows.Forms
                [void][System.Windows.Forms.MessageBox]::Show($message, 'Split-screen co-op could not start', 'OK', 'Error', 'Button1', 'DefaultDesktopOnly')
            } catch { }
            $toMenu = [bool]$WaitForPid
        } else { $null = Read-Host 'Press Enter to close' }
    }
    exit $(if ($FromGame) { 11 } else { 1 })
} finally {
    # No window may stay behind without its server (it would block the next start).
    if ($clients) { foreach ($process in @($clients.Values)) { if ($process -and -not $process.HasExited) { try { $process.Kill() } catch { } } } }
    if ($server -and -not $server.HasExited) { try { $server.Kill(); $server.WaitForExit() } catch { } }
    Hide-Splash
    Hide-Backdrop
    # The campaign is over and the credits have rolled: back to the main menu (SPLITSCREEN CO-OP screen).
    if ($serverLog -and (Test-Path -LiteralPath $serverLog) -and (Select-String -LiteralPath $serverLog -Pattern 'COOP campaign complete' -Quiet)) {
        Say 'Campaign complete. Back to the menu.' 'Green'
        # The next campaign begins at the beginning, not at the last chapter.
        try { [IO.File]::WriteAllText((Join-Path $dataRoot 'progress.cfg'), "chapter 0`nlevel CoopIntro`n") } catch { }
        $null = Start-MenuWindow
    } elseif ($toMenu) {
        Say 'Back to the menu.' 'Green'
        $null = Start-MenuWindow
    }
}
