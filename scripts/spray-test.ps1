param([ValidateRange(1024, 65533)][int]$Port = 64244, [switch]$Visible)
# Onslaught (CoopTank) waterfall spray test with a headless server and two DX10 clients.
# -coop_sprayprobe verifies, with menu-game logging (-coop_quietlog):
#   - one player stands by the falls while the other is away, then they swap: each client's
#     droplets (WaterDroplets_Amount) follow its own player
#   - walking near the falls streams no flow events from the server (fewer than 20 in 8 s;
#     the server-side spray graph sent 10 per frame)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
$gameRoot = Join-Path $repoRoot 'runtime\game'
if (Get-Process Crysis,CrysisHeadlessServer,CrysisDedicatedServer,Editor,EditorLauncher -ErrorAction SilentlyContinue) {
    throw 'Close game/server/editor processes before running spray-test.'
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

$runRoot = Join-Path $repoRoot ('runtime\spray-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $runRoot | Out-Null
$entries = @()
function Start-Peer([int]$Role) {
    $profile = Join-Path $runRoot "role$Role"
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    $logName = (Split-Path $runRoot -Leaf) + "-role$Role.log"
    $launchArgs = @('-mod', 'CrysisCoop', '-coop_sprayprobe', '-coop_quietlog', '-userpath', ('"' + $profile + '"'), '-logfile', $logName,
        '+con_restricted', '0', '+g_startFirstTime', '0')
    if ($Role -eq 0) {
        $exe = 'CrysisHeadlessServer.exe'
        $launchArgs = @('-coop_ai') + $launchArgs + @('+ai_IgnorePlayer', '1', '+sv_bind', '127.0.0.1', '+sv_port', "$Port",
            '+sv_lanonly', '1', '+sv_gamerules', 'InstantAction', '+sv_maxplayers', '4', '+g_timelimit', '0', '+map', '"CoopTank x"')
    } else {
        $exe = 'Crysis.exe'
        $launchArgs += @('-dx10', '+name', "SprayTester$Role", '+r_Fullscreen', '0', '+r_Width', '800', '+r_Height', '600',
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
    Write-Output "Onslaught spray test: $runRoot"
    $server = Start-Peer 0
    Wait-Marker $server 'AI level ready role=0 server=1' 240
    $clients = @(1, 2 | ForEach-Object { Start-Peer $_ })
    Wait-Marker $server 'SPRAYPROBE server done' 300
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

foreach ($line in ((Get-Content -LiteralPath $entries[0].Log -ErrorAction SilentlyContinue) | Where-Object { $_ -match 'SPRAYPROBE server ' })) {
    Write-Output "  $line"
}
$expectedChecks = @('ClientSprayFollowsOwnPlayer', 'ClientNoFlowStream')
$drops = @{}
foreach ($entry in ($entries | Where-Object { $_.Role -gt 0 })) {
    $log = if (Test-Path -LiteralPath $entry.Log) { [IO.File]::ReadAllText($entry.Log) } else { '' }
    foreach ($line in ($log -split "`r?`n" | Where-Object { $_ -match 'SPRAYPROBE client ' })) { Write-Output "  Role $($entry.Role): $line" }
    foreach ($name in $expectedChecks) {
        $m = [regex]::Match($log, "SPRAYPROBE check role=\d+ name=$name passed=(\d)")
        if (-not $m.Success) { $errors += "Role $($entry.Role) missing check: $name" }
        elseif ($m.Groups[1].Value -ne '1') { $errors += "Role $($entry.Role) check FAILED: $name" }
        else { Write-Output "  PASS client Role $($entry.Role) $name" }
    }
    if ($log -match 'Malformed packet|EndUpdateObject|UpdateAspectN') { $errors += "Role $($entry.Role) stream desync" }
    foreach ($m in [regex]::Matches($log, 'SPRAYPROBE client role=\d+ phase=(\d) maxDrops=\S+ lastDrops=([-\d.]+)')) {
        $drops["$($entry.Role).$($m.Groups[1].Value)"] = [double]$m.Groups[2].Value
    }
}
# A spray streamed from the server shows both clients the first player's value.
if ($drops.Count -eq 4) {
    if ([math]::Abs($drops['1.1'] - $drops['2.1']) -le 0.02 -or [math]::Abs($drops['1.2'] - $drops['2.2']) -le 0.02) {
        $errors += 'Both clients show the same spray while one player is by the falls and the other away'
    } else { Write-Output '  PASS clients differ by their own player''s distance' }
} else { $errors += 'Missing client phase samples' }

if ($errors.Count -gt 0) {
    Write-Output "FAIL:"
    foreach ($e in $errors) { Write-Output "  - $e" }
    exit 1
}
Write-Output "ALL CHECKS PASSED."
