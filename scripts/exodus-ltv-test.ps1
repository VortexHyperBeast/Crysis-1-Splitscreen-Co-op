param([ValidateRange(1024, 65533)][int]$Port = 64239, [switch]$Visible)
# Exodus (CoopSphere) 4-player LTV boarding & ride test with a headless server and 4 DX10 clients.
# -coop_exodusltvprobe verifies:
#   - A player sitting in Seat 1 (driver) is cleanly vacated to a passenger seat when Prophet boards
#   - Partial boarding (host in gunner Seat 2 while teammates remain outside) does NOT start the ride
#   - Staged Seat 3 -> Seat 2 transfer leaves the client cleanly linked (not stuck/unlinked)
#   - All 4 players aboard with a non-host in Seat 2 (gunner) sets PlayerInGunnerSeat=1, enables
#     vehicle_no_seat_change_and_exit on all 4 clients, starts LTVRideActive, and drives >15 m
#   - On LTVRideOver=1, the filter disables and all 4 clients exit cleanly via client eVAI_Exit
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
$gameRoot = Join-Path $repoRoot 'runtime\game'
if (Get-Process Crysis,CrysisHeadlessServer,CrysisDedicatedServer,Editor,EditorLauncher -ErrorAction SilentlyContinue) {
    throw 'Close game/server/editor processes before running exodus-ltv-test.'
}
if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP port $Port is in use." }
& (Join-Path $PSScriptRoot 'install.ps1') -IfNeeded
& (Join-Path $gameRoot 'Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe') --game $gameRoot --map CoopSphere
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

$runRoot = Join-Path $repoRoot ('runtime\exodus-ltv-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $runRoot | Out-Null
$entries = @()
function Start-Peer([int]$Role) {
    $profile = Join-Path $runRoot "role$Role"
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    $logName = (Split-Path $runRoot -Leaf) + "-role$Role.log"
    $launchArgs = @('-mod', 'CrysisCoop', '-coop_exodusltvprobe', '-userpath', ('"' + $profile + '"'), '-logfile', $logName,
        '+con_restricted', '0', '+g_startFirstTime', '0')
    if ($Role -eq 0) {
        $exe = 'CrysisHeadlessServer.exe'
        $launchArgs = @('-coop_ai', '-coop_sphere') + $launchArgs + @('+sv_bind', '127.0.0.1', '+sv_port', "$Port",
            '+sv_lanonly', '1', '+sv_gamerules', 'InstantAction', '+sv_maxplayers', '4', '+g_timelimit', '0', '+map', '"CoopSphere x"')
    } else {
        $exe = 'Crysis.exe'
        $launchArgs += @('-dx10', '+name', "ExodusTester$Role", '+r_Fullscreen', '0', '+r_Width', '640', '+r_Height', '480',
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
    Write-Output "Exodus 4-player LTV test: $runRoot"
    $server = Start-Peer 0
    Wait-Marker $server 'AI level ready role=0 server=1' 240
    foreach ($r in 1..4) {
        $null = Start-Peer $r
        Start-Sleep -Seconds 2
    }
    Wait-Marker $server 'EXODUSLTV server done' 300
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

$serverLog = if (Test-Path -LiteralPath $entries[0].Log) { [IO.File]::ReadAllText($entries[0].Log) } else { '' }
$expectedChecks = @(
    'ProphetVacatedDriverSeat', 'HoldsUntilAllAboard', 'StagedTransfer3To2Server',
    'NonHostGunnerSetsToken', 'RideStartsWithAllFourAboard', 'AllFourExitedCleanlyServer'
)
foreach ($name in $expectedChecks) {
    $m = [regex]::Match($serverLog, "EXODUSLTV check name=$name passed=(\d)")
    if (-not $m.Success) { $errors += "Server missing check: $name" }
    elseif ($m.Groups[1].Value -ne '1') { $errors += "Server check FAILED: $name" }
    else { Write-Output "  PASS server $name" }
}
foreach ($line in ($serverLog -split "`r?`n" | Where-Object { $_ -match 'EXODUSLTV server ' })) {
    Write-Output "  $line"
}

$phase2Seat2 = 0
foreach ($entry in ($entries | Where-Object { $_.Role -gt 0 })) {
    $log = if (Test-Path -LiteralPath $entry.Log) { [IO.File]::ReadAllText($entry.Log) } else { '' }
    if ($log -match 'Malformed packet|EndUpdateObject|UpdateAspectN') {
        $discLines = @($log -split "`r?`n" | Where-Object { $_ -match 'Malformed packet|EndUpdateObject|UpdateAspectN' })
        if ($discLines.Count -gt 0) { $errors += "Role $($entry.Role) stream desync: $($discLines[0])" }
    }
    $m2 = [regex]::Match($log, 'EXODUSLTV client phase=2 name=(\S+) linked=(\S+) seat=(\d+) filter=(\d+) phys=(-?\d+)')
    if ($m2.Success -and $m2.Groups[2].Value -eq 'AB2_Prophet_LTV' -and $m2.Groups[3].Value -eq '2') { $phase2Seat2++ }

    $m4 = [regex]::Match($log, 'EXODUSLTV client phase=4 name=(\S+) linked=(\S+) seat=(\d+) filter=(\d+) phys=(-?\d+)')
    if (-not $m4.Success) {
        $errors += "Role $($entry.Role) missing phase=4 (in-ride) state"
    } elseif ($m4.Groups[2].Value -ne 'AB2_Prophet_LTV' -or [int]$m4.Groups[3].Value -lt 2 -or $m4.Groups[4].Value -ne '1') {
        $errors += "Role $($entry.Role) bad phase=4 state: $($m4.Value)"
    } else {
        Write-Output "  PASS client Role $($entry.Role) in-ride linked=$($m4.Groups[2].Value) seat=$($m4.Groups[3].Value) filter=$($m4.Groups[4].Value)"
    }

    $m6 = [regex]::Match($log, 'EXODUSLTV client phase=6 name=(\S+) linked=(\S+) seat=(\d+) filter=(\d+) phys=(-?\d+)')
    if (-not $m6.Success) {
        $errors += "Role $($entry.Role) missing phase=6 (post-exit) state"
    } elseif ($m6.Groups[2].Value -ne 'none' -or $m6.Groups[3].Value -ne '0' -or $m6.Groups[4].Value -ne '0' -or $m6.Groups[5].Value -ne '4') {
        $errors += "Role $($entry.Role) stuck or bad post-exit state: $($m6.Value)"
    } else {
        Write-Output "  PASS client Role $($entry.Role) exited cleanly (linked=none filter=0 phys=4)"
    }
}
if ($phase2Seat2 -lt 1) {
    $errors += "No client confirmed linked in Seat 2 after staged 3->2 transfer (phase=2)"
} else {
    Write-Output "  PASS client StagedTransfer3To2Client ($phase2Seat2 client cleanly linked in seat 2)"
}

if ($errors.Count -gt 0) {
    Write-Output "FAIL:"
    foreach ($e in $errors) { Write-Output "  - $e" }
    exit 1
}
Write-Output "ALL CHECKS PASSED."
