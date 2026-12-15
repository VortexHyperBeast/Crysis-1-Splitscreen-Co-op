param([ValidateRange(1024, 65533)][int]$Port = 64242, [switch]$Visible)
# Contact (CoopIntro) time-of-day end-to-end test with a headless server and two DX10 clients.
# -coop_todprobe verifies:
#   - Water_Splash sets 5.78 (speed 0) after skipping the opening
#   - Aztec cutscene (cine_3) starts sunrise at 0.005 after 10 s idle without client jump/snap-back
#   - VistaView plays Island.Vista_View, sets Reached_vista=1 and lowers speed to 0.003
#   - Frozen ship (cine_6) sets 9.50 (speed 0, fog wall >= 0.40), holds 15 s, then resumes 0.02
#     without jumping ahead to 9.80+/10.33 and snapping back into the 9.53 fog wall
#   - Clock advances past 10.05 and clears volumetric fog (<= 0.05) on server and both clients.
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
$gameRoot = Join-Path $repoRoot 'runtime\game'
if (Get-Process Crysis,CrysisHeadlessServer,CrysisDedicatedServer,Editor,EditorLauncher -ErrorAction SilentlyContinue) {
    throw 'Close game/server/editor processes before running tod-test.'
}
if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP port $Port is in use." }
& (Join-Path $PSScriptRoot 'install.ps1') -IfNeeded
& (Join-Path $gameRoot 'Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe') --game $gameRoot --map CoopIntro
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

$runRoot = Join-Path $repoRoot ('runtime\tod-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $runRoot | Out-Null
$entries = @()
function Start-Peer([int]$Role) {
    $profile = Join-Path $runRoot "role$Role"
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    $logName = (Split-Path $runRoot -Leaf) + "-role$Role.log"
    $launchArgs = @('-mod', 'CrysisCoop', '-coop_quietlog', '-coop_defaultdifficulty', '-coop_todprobe', '-userpath', ('"' + $profile + '"'), '-logfile', $logName,
        '+con_restricted', '0', '+g_startFirstTime', '0')
    if ($Role -eq 0) {
        $exe = 'CrysisHeadlessServer.exe'
        $launchArgs = @('-coop_ai', '-coop_island', '-coop_intro') + $launchArgs + @('+ai_IgnorePlayer', '1',
            '+sv_bind', '127.0.0.1', '+sv_port', "$Port", '+sv_lanonly', '1', '+sv_gamerules', 'InstantAction',
            '+sv_maxplayers', '4', '+g_timelimit', '0', '+map', '"CoopIntro x"')
    } else {
        $exe = 'Crysis.exe'
        $launchArgs += @('-dx10', '+name', "TodTester$Role", '+r_Fullscreen', '0', '+r_Width', '800', '+r_Height', '600',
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
            if ((Read-Log $peer) -match 'CRASH DETECTED|Failed ReconfigureObject|Malformed packet|UpdateAspectN') { throw "Role $($peer.Role) failed; see $($peer.EngineLog)" }
        }
        if ((Read-Log $Entry) -match $Pattern) { return }
        Start-Sleep -Seconds 1
    }
    throw "Timed out waiting for role $($Entry.Role): $Pattern"
}

$failure = $null
try {
    Write-Output "Island TOD test: $runRoot"
    $server = Start-Peer 0
    Wait-Marker $server 'AI level ready role=0 server=1' 240
    $clients = @(1, 2 | ForEach-Object { Start-Peer $_ })
    Wait-Marker $server 'TODPROBE server done' 360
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
$serverChecks = @('WaterSplash578', 'AztecStarts005', 'AztecClockAdvances', 'VistaSets003', 'BoatSets950', 'BoatStarts002', 'BoatClearsFogPast1001')
foreach ($name in $serverChecks) {
    $m = [regex]::Match($serverLog, "TODPROBE check role=0 name=$name passed=(\d)")
    if (-not $m.Success -or $m.Groups[1].Value -ne '1') { $errors += "Server check failed: $name" }
    else { Write-Output "  PASS [server] $name" }
}
if ($serverLog -match 'TOD (sample|publish) .*range=0\.000-0\.000') { $errors += 'Server lost mission clock range (0-0)' }

$clientChecks = @('ClientAztecNoJump', 'ClientBoatNoJump', 'ClientFogPeaksAndClears', 'ClientReachedMorning')
foreach ($entry in ($entries | Where-Object { $_.Role -gt 0 })) {
    $log = if (Test-Path -LiteralPath $entry.Log) { [IO.File]::ReadAllText($entry.Log) } else { '' }
    foreach ($name in $clientChecks) {
        $m = [regex]::Match($log, "TODPROBE check role=\d+ name=$name passed=(\d)")
        if (-not $m.Success -or $m.Groups[1].Value -ne '1') { $errors += "Client role=$($entry.Role) check failed: $name" }
        else { Write-Output "  PASS [client$($entry.Role)] $name" }
    }
    $summary = [regex]::Match($log, 'TODPROBE client summary .*')
    if ($summary.Success) { Write-Output "  $($summary.Value)" }
    if ($log -match 'TODPROBE client JUMP') { $errors += "Client role=$($entry.Role) recorded an unexpected time jump" }
    if ($log -match 'UpdateAspectN|EndUpdateObject|Malformed packet') { $errors += "Client role=$($entry.Role) stream error" }
}

if ($errors.Count) {
    $errors | ForEach-Object { Write-Output "FAIL: $_" }
    throw "Island TOD test failed ($($errors.Count) issues). Logs: $runRoot"
}
Write-Output "Island TOD test passed. Logs: $runRoot"
