param([ValidateRange(1024, 65531)][int]$Port = 64246, [switch]$Visible,
    [ValidateRange(0,500)][int]$DelayMilliseconds = 60, [ValidateRange(0,500)][int]$JitterMilliseconds = 40)
# Onslaught (CoopTank) tank machine gun test with a headless server and two DX10 clients.
# Clients connect through the UDP relay (udp-relay.mjs, Node.js) with latency and jitter,
# which bunch the gunner's shots on the other client as a real link does.
# -coop_tankgunprobe seats one player as the start tank's gunner and the other as its driver;
# the gunner holds a 3.5 s burst, then a 7.5 s one past the overheat, on the machine gun
# (VehicleUSMachinegun, Rapid). Checks on the other client, per burst: one rapid-fire loop,
# never two at once, and it stays on until the last shot lands (at most one shot without it).
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'network-relay.ps1')
$repoRoot = Split-Path $PSScriptRoot
$gameRoot = Join-Path $repoRoot 'runtime\game'
if (Get-Process Crysis,CrysisHeadlessServer,CrysisDedicatedServer,Editor,EditorLauncher -ErrorAction SilentlyContinue) {
    throw 'Close game/server/editor processes before running tank-gun-test.'
}
if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP port $Port is in use." }
& (Join-Path $PSScriptRoot 'install.ps1') -IfNeeded
& (Join-Path $gameRoot 'Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe') --game $gameRoot --map CoopTank
if ($LASTEXITCODE -ne 0) { throw "Level generator failed ($LASTEXITCODE)." }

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

$runRoot = Join-Path $repoRoot ('runtime\tank-gun-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $runRoot | Out-Null
$entries = @()
function Start-Peer([int]$Role) {
    $profile = Join-Path $runRoot "role$Role"
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    $logName = (Split-Path $runRoot -Leaf) + "-role$Role.log"
    $launchArgs = @('-mod', 'CrysisCoop', '-coop_tankgunprobe', '-coop_quietlog', '-userpath', ('"' + $profile + '"'), '-logfile', $logName,
        '+con_restricted', '0', '+g_startFirstTime', '0')
    if ($Role -eq 0) {
        $exe = 'CrysisHeadlessServer.exe'
        $launchArgs = @('-coop_ai') + $launchArgs + @('+ai_IgnorePlayer', '1', '+sv_bind', '127.0.0.1', '+sv_port', "$Port",
            '+sv_lanonly', '1', '+sv_gamerules', 'InstantAction', '+sv_maxplayers', '4', '+g_timelimit', '0', '+map', '"CoopTank x"')
    } else {
        $exe = 'Crysis.exe'
        $launchArgs += @('-dx10', '+name', "TankGunTester$Role", '+r_Fullscreen', '0', '+r_Width', '800', '+r_Height', '600',
            '+s_SFXVolume', '0', '+s_MusicVolume', '0', '+s_DialogVolume', '0', '+connect', '127.0.0.1', "$($Port + $Role)")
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
$relay = $null
try {
    Write-Output "Onslaught tank machine gun test: $runRoot"
    $server = Start-Peer 0
    Wait-Marker $server 'AI level ready role=0 server=1' 240
    $relay = Start-CoopRelay $runRoot $Port $DelayMilliseconds 0 $JitterMilliseconds 0 2
    # Clients load one at a time.
    $null = Start-Peer 1
    Wait-Marker $entries[1] 'AI spawned role=' 180
    $null = Start-Peer 2
    Wait-Marker $server 'TANKGUN server done' 300
    Start-Sleep -Seconds 2
} catch { $failure = $_.Exception.Message }
finally {
    if ($relay) { Stop-CoopRelay $relay }
    foreach ($entry in ($entries | Sort-Object Role -Descending)) {
        if (-not $entry.Process.HasExited) { $entry.Process.Kill(); $entry.Process.WaitForExit() }
        if (Test-Path -LiteralPath $entry.EngineLog) { Move-Item -LiteralPath $entry.EngineLog -Destination $entry.Log -Force }
    }
}

$errors = @()
if ($failure) { $errors += $failure }

$serverLog = if (Test-Path -LiteralPath $entries[0].Log) { [IO.File]::ReadAllText($entries[0].Log) } else { '' }
foreach ($line in ($serverLog -split "`r?`n" | Where-Object { $_ -match 'TANKGUN (server|check)' })) { Write-Output "  $line" }
if ($serverLog -notmatch 'TANKGUN check role=0 name=Seated passed=1') { $errors += 'Server could not seat the players' }
$checks = @{}
foreach ($entry in ($entries | Where-Object { $_.Role -gt 0 })) {
    $log = if (Test-Path -LiteralPath $entry.Log) { [IO.File]::ReadAllText($entry.Log) } else { '' }
    foreach ($line in ($log -split "`r?`n" | Where-Object { $_ -match 'TANKGUN client ' })) { Write-Output "  Role $($entry.Role): $line" }
    foreach ($m in [regex]::Matches($log, 'TANKGUN check role=\d+ name=(\w+) passed=(\d)')) {
        $checks[$m.Groups[1].Value] = $true
        if ($m.Groups[2].Value -ne '1') { $errors += "Role $($entry.Role) check FAILED: $($m.Groups[1].Value)" }
        else { Write-Output "  PASS client Role $($entry.Role) $($m.Groups[1].Value)" }
    }
    if ($log -match 'Malformed packet|EndUpdateObject|UpdateAspectN') { $errors += "Role $($entry.Role) stream desync" }
}
foreach ($name in @('GunnerFires', 'GunnerFiresOverheat', 'ObserverLoopShortBurst', 'ObserverLoopOverheat')) {
    if (-not $checks.ContainsKey($name)) { $errors += "Missing check: $name" }
}

if ($errors.Count -gt 0) {
    Write-Output "FAIL:"
    foreach ($e in $errors) { Write-Output "  - $e" }
    exit 1
}
Write-Output "ALL CHECKS PASSED."
