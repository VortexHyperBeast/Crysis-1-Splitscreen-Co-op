param([ValidateRange(60, 1200)][int]$Seconds = 300, [ValidateRange(1024, 65533)][int]$Port = 64230, [switch]$Visible)
# Exodus' hillside Trooper fight with a headless server and two DX10 clients.
# The server's -coop_trooperprobe takes the team into the AB1_Meet_Keegan trigger
# (invulnerable), later kills the first wave so Scouts carry in the next.
# -coop_alienpos makes every peer log each alien that moves farther in one frame
# than its speed carries it (ALIEN snap) and its graph states (ALIEN state).
# Prints snaps per peer and whether clients' carried Troopers played their pose
# and the tumble out of it. Clients run on a separate desktop; -Visible opts out.
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
$gameRoot = Join-Path $repoRoot 'runtime\game'
if (Get-Process Crysis,CrysisHeadlessServer,CrysisDedicatedServer,Editor,EditorLauncher -ErrorAction SilentlyContinue) {
    throw 'Close game/server/editor processes before the Trooper test.'
}
if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP port $Port is in use." }
& (Join-Path $PSScriptRoot 'install.ps1') -IfNeeded
& (Join-Path $gameRoot 'Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe') --game $gameRoot
if ($LASTEXITCODE -ne 0) { throw "Level generator failed ($LASTEXITCODE)." }

if (-not $Visible -and -not ('CoopTestDesktop' -as [type])) {
    # A separate, non-interactive desktop: the game cannot take the user's focus.
    Add-Type -TypeDefinition @'
using System; using System.ComponentModel; using System.Diagnostics; using System.Runtime.InteropServices; using System.Text;
public static class CoopTestDesktop {
    static IntPtr desktop;
    [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
    struct StartupInfo { public int cb; public string reserved, desktop, title; public int x,y,width,height,xChars,yChars,fill,flags;
        public short show,reservedBytes; public IntPtr reservedPtr,input,output,error; }
    [StructLayout(LayoutKind.Sequential)] struct ProcessInfo { public IntPtr process,thread; public int processId,threadId; }
    [DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern IntPtr CreateDesktop(string name,IntPtr device,IntPtr mode,int flags,uint access,IntPtr security);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern bool CreateProcess(string app,StringBuilder command,IntPtr processSecurity,IntPtr threadSecurity,
        bool inherit,uint flags,IntPtr environment,string directory,ref StartupInfo startup,out ProcessInfo process);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    public static Process Start(string app,string arguments,string directory) {
        if (desktop == IntPtr.Zero) {
            desktop=CreateDesktop("CrysisCoopTests",IntPtr.Zero,IntPtr.Zero,0,0x01ff,IntPtr.Zero);
            if (desktop==IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
        }
        var startup=new StartupInfo { cb=Marshal.SizeOf(typeof(StartupInfo)),desktop="CrysisCoopTests" };
        ProcessInfo info;
        if (!CreateProcess(app,new StringBuilder("\""+app+"\" "+arguments),IntPtr.Zero,IntPtr.Zero,false,
            0x08000000,IntPtr.Zero,directory,ref startup,out info)) throw new Win32Exception(Marshal.GetLastWin32Error());
        try { var process=Process.GetProcessById(info.processId); var handle=process.Handle; return process; }
        finally { CloseHandle(info.thread); CloseHandle(info.process); }
    }
}
'@
}

$runRoot = Join-Path $repoRoot ('runtime\trooper-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $runRoot | Out-Null
$entries = @()
function Start-Peer([int]$Role) {
    $profile = Join-Path $runRoot "role$Role"
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    $logName = (Split-Path $runRoot -Leaf) + "-role$Role.log"
    $launchArgs = @('-mod', 'CrysisCoop', '-coop_alienpos', '-userpath', ('"' + $profile + '"'), '-logfile', $logName,
        '+con_restricted', '0', '+g_startFirstTime', '0')
    if ($Role -eq 0) {
        $exe = 'CrysisHeadlessServer.exe'
        $launchArgs = @('-coop_ai', '-coop_sphere', '-coop_trooperprobe') + $launchArgs + @('+sv_bind', '127.0.0.1', '+sv_port', "$Port",
            '+sv_lanonly', '1', '+sv_gamerules', 'InstantAction', '+sv_maxplayers', '4', '+g_timelimit', '0', '+map', '"CoopSphere x"')
    } else {
        $exe = 'Crysis.exe'
        $launchArgs += @('-dx10', '+name', "Trooper$Role", '+r_Fullscreen', '0', '+r_Width', '800', '+r_Height', '600',
            '+s_SFXVolume', '0', '+s_MusicVolume', '0', '+s_DialogVolume', '0', '+connect', '127.0.0.1', "$Port")
    }
    $path = Join-Path $gameRoot "Bin64\$exe"
    $process = if ($Role -eq 0 -or $Visible) {
        Start-Process -FilePath $path -ArgumentList $launchArgs -WorkingDirectory $gameRoot -WindowStyle Hidden -PassThru
    } else { [CoopTestDesktop]::Start($path, ($launchArgs -join ' '), $gameRoot) }
    $null = $process.Handle
    $script:entries += [pscustomobject]@{ Role = $Role; Process = $process; EngineLog = (Join-Path $gameRoot $logName); Log = (Join-Path $profile 'engine.log') }
    return $script:entries[-1]
}
function Read-Log($Entry) {
    if (-not (Test-Path -LiteralPath $Entry.EngineLog)) { return '' }
    $stream = [IO.File]::Open($Entry.EngineLog, 'Open', 'Read', 'ReadWrite')
    try { (New-Object IO.StreamReader $stream).ReadToEnd() } finally { $stream.Dispose() }
}
function Wait-Marker($Entry, [string]$Pattern, [int]$Timeout) {
    $deadline = [DateTime]::UtcNow.AddSeconds($Timeout)
    while ([DateTime]::UtcNow -lt $deadline) {
        foreach ($peer in $entries) {
            if ($peer.Process.HasExited) { throw "Role $($peer.Role) exited; see $($peer.EngineLog)" }
            if ((Read-Log $peer) -match 'CRASH DETECTED') { throw "Role $($peer.Role) crashed; see $($peer.EngineLog)" }
        }
        if ((Read-Log $Entry) -match $Pattern) { return }
        Start-Sleep -Seconds 1
    }
    throw "Timed out waiting for role $($Entry.Role): $Pattern"
}

$failure = $null
try {
    Write-Output "Trooper test: $runRoot"
    $server = Start-Peer 0
    Wait-Marker $server 'AI level ready role=0 server=1' 240
    $clients = @(1, 2 | ForEach-Object { Start-Peer $_ })
    Wait-Marker $server 'ALIEN probe placed' 420
    Write-Output "Team placed; observing $Seconds s."
    $end = [DateTime]::UtcNow.AddSeconds($Seconds)
    while ([DateTime]::UtcNow -lt $end) {
        foreach ($peer in $entries) { if ($peer.Process.HasExited) { throw "Role $($peer.Role) exited; see $($peer.EngineLog)" } }
        Start-Sleep -Seconds 5
    }
} catch { $failure = $_.Exception.Message }
finally {
    foreach ($entry in ($entries | Sort-Object Role -Descending)) {
        if (-not $entry.Process.HasExited) { $entry.Process.Kill(); $entry.Process.WaitForExit() }
        if (Test-Path -LiteralPath $entry.EngineLog) { Move-Item -LiteralPath $entry.EngineLog -Destination $entry.Log -Force }
    }
}

foreach ($entry in $entries) {
    if (-not (Test-Path -LiteralPath $entry.Log)) { continue }
    $text = [IO.File]::ReadAllText($entry.Log)
    $snaps = @([regex]::Matches($text, 'ALIEN snap side=\w+ name=(\S+) class=Trooper .*? moved=(\S+) .*? state=(\S+) air=(\S+) jump=(-?\d+) exact=(\d)'))
    $summary = $snaps | Group-Object { $_.Groups[3].Value } | Sort-Object Count -Descending | ForEach-Object { "$($_.Name)=$($_.Count)" }
    Write-Output ("role{0}: Trooper snaps={1} over 3 m={2} by state: {3}" -f $entry.Role, $snaps.Count,
        @($snaps | Where-Object { [double]$_.Groups[2].Value -gt 3 }).Count, ($summary -join ' '))
    $kills = @([regex]::Matches($text, 'ALIEN probe killed')).Count
    if ($entry.Role -eq 0) {
        Write-Output ("  server: melee hits={0} drops={1} probe kills={2} jumps={3} links={4} fly actions={5}" -f
            @([regex]::Matches($text, 'ALIEN melee hit')).Count, @([regex]::Matches($text, 'ALIEN drop name')).Count, $kills,
            @([regex]::Matches($text, 'ALIEN jump name')).Count, @([regex]::Matches($text, 'ALIEN navjump start')).Count,
            @([regex]::Matches($text, 'ALIEN fly action name')).Count)
    } else {
        Write-Output ("  client: links={0} fly actions shown={1} GrabbedByScout={2} GrabbedByScoutToFly={3}" -f
            @([regex]::Matches($text, 'ALIEN navjump received')).Count, @([regex]::Matches($text, 'ALIEN fly action shown')).Count,
            @([regex]::Matches($text, 'state=GrabbedByScout\r?\n')).Count, @([regex]::Matches($text, 'state=GrabbedByScoutToFly')).Count)
    }
}
if ($failure) { throw "$failure Run: $runRoot" }
Write-Output "Logs: $runRoot"
