param(
    [ValidateRange(1024, 65533)][int]$Port = 64245,
    [switch]$Visible
)
# 4-player campaign level transition test: walks a headless server and 4 DX10 clients
# through CoopVillage -> CoopRescue -> CoopHarbor -> CoopTank -> CoopMine -> CoopCore ->
# CoopIce -> CoopSphere -> CoopAscension -> CoopFleet, failing immediately on any crash,
# unexpected exit, or network disconnect. On each level the server puts a living NPC through
# Ragdoll -> Sleep -> Alive, the order that crashed a loading client in StandUp (CoopSleep.h).
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
$gameRoot = Join-Path $repoRoot 'runtime\game'
if (Get-Process Crysis,CrysisHeadlessServer,CrysisDedicatedServer,Editor,EditorLauncher -ErrorAction SilentlyContinue) {
    throw 'Close game/server/editor processes before running transition-test.'
}
if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP port $Port is in use." }
& (Join-Path $PSScriptRoot 'install.ps1') -IfNeeded
& (Join-Path $gameRoot 'Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe') --game $gameRoot --auto
if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne 3) { throw "Level generator failed ($LASTEXITCODE)." }

if (-not $Visible -and -not ('CoopTestDesktop' -as [type])) {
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

$runRoot = Join-Path $repoRoot ('runtime\transition-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $runRoot | Out-Null
$entries = @()
function Start-Peer([int]$Role) {
    $profile = Join-Path $runRoot "role$Role"
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    $logName = (Split-Path $runRoot -Leaf) + "-role$Role.log"
    $launchArgs = @('-mod', 'CrysisCoop', '-coop_transitionprobe', '-userpath', ('"' + $profile + '"'), '-logfile', $logName,
        '+con_restricted', '0', '+g_startFirstTime', '0')
    if ($Role -eq 0) {
        $exe = 'CrysisHeadlessServer.exe'
        $launchArgs = @('-coop_ai', '-coop_village') + $launchArgs + @('+sv_bind', '127.0.0.1', '+sv_port', "$Port",
            '+sv_lanonly', '1', '+sv_gamerules', 'InstantAction', '+sv_maxplayers', '4', '+g_timelimit', '0', '+map', '"CoopVillage x"')
    } else {
        $exe = 'Crysis.exe'
        $launchArgs += @('-dx10', '+name', "TransTester$Role", '+r_Fullscreen', '0', '+r_Width', '640', '+r_Height', '480',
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
    $lastProgress = ''
    while ([DateTime]::UtcNow -lt $deadline) {
        foreach ($peer in $entries) {
            if ($peer.Process.HasExited) { throw "Role $($peer.Role) exited (code $($peer.Process.ExitCode)); see $($peer.EngineLog)" }
            $log = Read-Log $peer
            if ($log -match 'CRASH DETECTED') { throw "Role $($peer.Role) CRASHED; see $($peer.EngineLog)" }
            if ($peer.Role -gt 0 -and $log -match 'Disconnect 127\.0\.0\.1:|Failed ReconfigureObject|Malformed packet|UpdateAspect') {
                throw "Role $($peer.Role) disconnected/desynced; see $($peer.EngineLog)"
            }
        }
        $srvLog = Read-Log $Entry
        $matches = [regex]::Matches($srvLog, '\[CrysisCoop\] TRANSITIONPROBE server [^\r\n]+')
        if ($matches.Count -gt 0) {
            $cur = $matches[$matches.Count - 1].Value
            if ($cur -ne $lastProgress) {
                Write-Output "  $cur"
                $lastProgress = $cur
            }
        }
        if ($srvLog -match $Pattern) { return }
        Start-Sleep -Seconds 2
    }
    throw "Timed out waiting for role $($Entry.Role): $Pattern"
}

$failure = $null
try {
    Write-Output "4-player campaign transition test: $runRoot"
    $server = Start-Peer 0
    Wait-Marker $server 'AI level ready role=0 server=1' 240
    foreach ($r in 1..4) {
        $null = Start-Peer $r
        Start-Sleep -Seconds 2
    }
    Wait-Marker $server 'TRANSITIONPROBE server done' 900
    Start-Sleep -Seconds 2
} catch { $failure = $_.Exception.Message }
finally {
    foreach ($entry in ($entries | Sort-Object Role -Descending)) {
        if (-not $entry.Process.HasExited) { $entry.Process.Kill(); $entry.Process.WaitForExit() }
        if (Test-Path -LiteralPath $entry.EngineLog) { Move-Item -LiteralPath $entry.EngineLog -Destination $entry.Log -Force }
    }
}

$errors = @()
if ($failure) { $errors += $failure }
$levels = @('CoopVillage', 'CoopRescue', 'CoopHarbor', 'CoopTank', 'CoopMine', 'CoopCore', 'CoopIce', 'CoopSphere', 'CoopAscension', 'CoopFleet')
$server = $entries | Where-Object { $_.Role -eq 0 } | Select-Object -First 1
$serverLog = if ($server -and (Test-Path -LiteralPath $server.Log)) { [IO.File]::ReadAllText($server.Log) } else { '' }
$woke = [regex]::Matches($serverLog, 'TRANSITIONPROBE sleep woke level=\S+ npc=\S+ living=(\d)')
if ($woke.Count -eq 0) { $errors += 'Server never ran the Ragdoll -> Sleep -> Alive wake-up' }
foreach ($match in $woke) { if ($match.Groups[1].Value -ne '1') { $errors += "Server NPC not living after wake: $($match.Value)" } }
foreach ($entry in ($entries | Where-Object { $_.Role -gt 0 })) {
    $clientLog = if (Test-Path -LiteralPath $entry.Log) { [IO.File]::ReadAllText($entry.Log) } else { '' }
    if ($clientLog -match 'CRASH DETECTED') { $errors += "Role $($entry.Role) CRASHED" }
    if ($woke.Count -gt 0 -and $clientLog -notmatch 'ACTOR wake without stand-up') {
        $errors += "Role $($entry.Role) never woke the probe NPC without StandUp"
    }
    foreach ($lvl in $levels) {
        if ($clientLog -notmatch "TRANSITIONPROBE client level=$lvl ") {
            $errors += "Role $($entry.Role) never reached $lvl"
        }
    }
}

Write-Output "Logs: $runRoot"
if ($errors.Count -gt 0) {
    foreach ($err in $errors) { Write-Output "FAIL: $err" }
    exit 1
}
Write-Output "PASS: all 4 clients survived all 9 campaign level transitions and $($woke.Count) NPC wake-ups without StandUp."
exit 0
