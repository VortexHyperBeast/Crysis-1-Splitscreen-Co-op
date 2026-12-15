param([string]$Map = 'CoopSphere', [ValidateRange(30, 600)][int]$RemapAfter = 90, [ValidateRange(10, 300)][int]$Observe = 30,
    [ValidateRange(1024, 65533)][int]$Port = 64240, [switch]$Visible)
# Internet join through NAT traversal and recovery after the host's NAT mapping changes.
# A local mock master (http://127.0.0.1, coop_master_host) lists the headless server under
# its real public IP but hands out its NAT socket on loopback, so the punch, both UDP relays
# and the game run on this machine. The client joins with coop_nat_connect <public IP>, the
# path of the menu's CONNECT. -coop_natremaptest moves the host's NAT socket to a new port
# $RemapAfter s after the peer punched, as a CGNAT remap would; the client must re-lock onto
# it and stay in game. STUN uses the real public servers. Clients run on a separate desktop.
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
$gameRoot = Join-Path $repoRoot 'runtime\game'
if (Get-Process Crysis,CrysisHeadlessServer,CrysisDedicatedServer,Editor,EditorLauncher -ErrorAction SilentlyContinue) {
    throw 'Close game/server/editor processes before the NAT test.'
}
if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP port $Port is in use." }
if (Get-NetTCPConnection -LocalPort 80 -State Listen -ErrorAction SilentlyContinue) { throw 'TCP port 80 is in use (mock master).' }
& (Join-Path $PSScriptRoot 'install.ps1') -IfNeeded
& (Join-Path $gameRoot 'Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe') --game $gameRoot
if ($LASTEXITCODE -ne 0) { throw "Level generator failed ($LASTEXITCODE)." }

if (-not ('CoopMockMaster' -as [type])) {
    Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Net; using System.Net.Sockets; using System.Text;
using System.Text.RegularExpressions; using System.Threading;
// The master server endpoints CCoopMaster/CCoopNat use, for one server, with its NAT socket on loopback.
public static class CoopMockMaster {
    static TcpListener listener; static readonly object gate = new object();
    static readonly List<string> pending = new List<string>(); public static readonly List<string> Requests = new List<string>();
    public static string HostPublicIp = ""; public static int HostPort; public static string Announce = "";
    static string Field(string json, string key) {
        var m = Regex.Match(json, "\"" + key + "\":\\s*(\"([^\"]*)\"|(-?\\d+))");
        return !m.Success ? "" : (m.Groups[2].Success ? m.Groups[2].Value : m.Groups[3].Value);
    }
    public static void Start() {
        listener = new TcpListener(IPAddress.Loopback, 80); listener.Start();
        new Thread(() => { try { while (true) Serve(listener.AcceptTcpClient()); } catch (Exception) {} }) { IsBackground = true }.Start();
    }
    public static void Stop() { if (listener != null) listener.Stop(); }
    static void Serve(TcpClient client) {
        using (client) {
            var stream = client.GetStream(); stream.ReadTimeout = 5000;
            var raw = new List<byte>(); var buf = new byte[4096]; int headerEnd = -1, length = 0;
            while (true) {
                int n = stream.Read(buf, 0, buf.Length); if (n <= 0) return;
                for (int i = 0; i < n; i++) raw.Add(buf[i]);
                var text = Encoding.UTF8.GetString(raw.ToArray());
                if (headerEnd < 0 && (headerEnd = text.IndexOf("\r\n\r\n")) >= 0) {
                    var m = Regex.Match(text.Substring(0, headerEnd), "Content-Length:\\s*(\\d+)", RegexOptions.IgnoreCase);
                    length = m.Success ? int.Parse(m.Groups[1].Value) : 0;
                }
                if (headerEnd >= 0 && raw.Count >= headerEnd + 4 + length) break;
            }
            var all = Encoding.UTF8.GetString(raw.ToArray());
            var line = all.Substring(0, all.IndexOf("\r\n")); var body = all.Substring(headerEnd + 4);
            var path = line.Split(' ')[1]; int status = 200; string reply;
            lock (gate) {
                Requests.Add(DateTime.Now.ToString("HH:mm:ss.fff") + " " + line.Split(' ')[0] + " " + path + " " + body);
                if (path.StartsWith("/api/servers/announce")) {
                    Announce = body; var ip = Field(body, "stun_ip"); if (ip != "") HostPublicIp = ip;
                    reply = "{\"ok\":true,\"id\":\"nattest\",\"ip\":\"" + HostPublicIp + "\"}";
                } else if (path.StartsWith("/api/servers/remove")) reply = "{\"ok\":true}";
                else if (path.StartsWith("/api/servers")) {
                    // client_ip differs from the host's so the client does not take the same-house LAN shortcut.
                    var list = HostPublicIp == "" || HostPort == 0 ? "" : "{\"id\":\"nattest\",\"ip\":\"" + HostPublicIp + "\",\"port\":" +
                        Field(Announce, "port") + ",\"stun_ip\":\"127.0.0.1\",\"stun_port\":" + HostPort + ",\"local_ip\":\"\",\"nat_type\":\"cone\"," +
                        "\"upnp_ok\":0,\"server_name\":\"NAT test\",\"map_name\":\"" + Field(Announce, "map_name") + "\",\"version\":\"" + Field(Announce, "version") + "\"}";
                    reply = "{\"client_ip\":\"198.51.100.7\",\"servers\":[" + list + "]}";
                } else if (path.StartsWith("/api/nat/punch")) {
                    pending.Add(body);
                    reply = "{\"ok\":true,\"stun_ip\":\"127.0.0.1\",\"stun_port\":" + HostPort + ",\"nat_type\":\"cone\"}";
                } else if (path.StartsWith("/api/nat/pending")) {
                    reply = "{\"poll_ms\":1000,\"requests\":[" + string.Join(",", pending) + "]}"; pending.Clear();
                } else { status = 404; reply = "{\"error\":\"not found\"}"; }
            }
            var bytes = Encoding.UTF8.GetBytes(reply);
            var head = Encoding.ASCII.GetBytes("HTTP/1.1 " + status + (status == 200 ? " OK" : " Not Found") +
                "\r\nContent-Type: application/json\r\nContent-Length: " + bytes.Length + "\r\nConnection: close\r\n\r\n");
            stream.Write(head, 0, head.Length); stream.Write(bytes, 0, bytes.Length);
        }
    }
}
'@
}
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

# The menu's chapter for $Map, with the server flags Create Game uses.
$start = Select-String -LiteralPath (Join-Path $repoRoot 'Code\CoopMenu.cpp') -Pattern '^\s*\{ "(\w+)", "(\w+)", "([^"]+)" \},' |
    ForEach-Object { $g = $_.Matches[0].Groups; [pscustomobject]@{ Map = $g[2].Value; Flags = $g[3].Value } } | Where-Object Map -eq $Map | Select-Object -First 1
if (-not $start) { throw "No menu chapter uses map $Map." }
$runRoot = Join-Path $repoRoot ('runtime\nat-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $runRoot | Out-Null
$entries = @()
function Start-Peer([int]$Role, [string]$HostIp) {
    $profile = Join-Path $runRoot "role$Role"
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    $logName = (Split-Path $runRoot -Leaf) + "-role$Role.log"
    $launchArgs = @('-mod', 'CrysisCoop', '-userpath', ('"' + $profile + '"'), '-logfile', $logName,
        '+con_restricted', '0', '+g_startFirstTime', '0', '+coop_master_host', '127.0.0.1', '+coop_upnp', '0', '+coop_nat', '1')
    if ($Role -eq 0) {
        $exe = 'CrysisHeadlessServer.exe'
        $launchArgs = @('-coop_ai', '-coop_natremaptest', "$RemapAfter") + ($start.Flags -split ' ') + $launchArgs + @('+sv_port', "$Port",
            '+sv_lanonly', '1', '+sv_cheatprotection', '0', '+sv_gamerules', 'InstantAction', '+sv_maxplayers', '4', '+g_timelimit', '0',
            '+coop_master_announce', '1', '+map', ('"' + $start.Map + ' x"'))
    } else {
        $exe = 'Crysis.exe'
        $launchArgs += @('-dx10', '+name', "NatTest$Role", '+r_Fullscreen', '0', '+r_Width', '800', '+r_Height', '600',
            '+s_SFXVolume', '0', '+s_MusicVolume', '0', '+s_DialogVolume', '0', '+coop_nat_connect', $HostIp)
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
function Assert-Alive {
    foreach ($peer in $entries) {
        if ($peer.Process.HasExited) { throw "Role $($peer.Role) exited; see $($peer.EngineLog)" }
        if ((Read-Log $peer) -match 'CRASH DETECTED') { throw "Role $($peer.Role) crashed; see $($peer.EngineLog)" }
    }
}
function Wait-Marker($Entry, [string]$Pattern, [int]$Timeout) {
    $deadline = [DateTime]::UtcNow.AddSeconds($Timeout)
    while ([DateTime]::UtcNow -lt $deadline) {
        Assert-Alive
        $m = [regex]::Match((Read-Log $Entry), $Pattern)
        if ($m.Success) { return $m }
        Start-Sleep -Seconds 1
    }
    throw "Timed out waiting for role $($Entry.Role): $Pattern"
}

$failure = $null
$checks = [ordered]@{}
try {
    Write-Output "NAT test: $runRoot ($($start.Map))"
    [CoopMockMaster]::Start()
    $server = Start-Peer 0
    $ready = Wait-Marker $server 'NAT host STUN ready external=(\d+\.\d+\.\d+\.\d+):\d+ \S+ local=\S* localPort=(\d+)' 240
    [CoopMockMaster]::HostPort = [int]$ready.Groups[2].Value
    Wait-Marker $server 'AI level ready role=0 server=1' 240 | Out-Null
    $deadline = [DateTime]::UtcNow.AddSeconds(60)
    while (-not [CoopMockMaster]::HostPublicIp) {
        if ([DateTime]::UtcNow -gt $deadline) { throw 'The server never announced its STUN address to the mock master.' }
        Assert-Alive; Start-Sleep -Seconds 1
    }
    $hostIp = [CoopMockMaster]::HostPublicIp
    Write-Output "Server ready; public $hostIp, NAT socket 127.0.0.1:$([CoopMockMaster]::HostPort)."
    $client = Start-Peer 1 $hostIp

    Wait-Marker $client "NAT JoinIP $([regex]::Escape($hostIp)) matched master server" 120 | Out-Null
    $checks['CONNECT by IP found the host in a fresh list'] = $true
    Wait-Marker $client 'NAT client punched direct' 60 | Out-Null
    $checks['Client punched the host'] = $true
    Wait-Marker $client 'NetworkEvent type=11 ' 420 | Out-Null
    $checks['Client reached the game'] = $true
    $inGameAt = [DateTime]::UtcNow

    $remap = Wait-Marker $server 'NAT host test remap localPort=\d+ -> (\d+)' ($RemapAfter + 300)
    $newPort = [int]$remap.Groups[1].Value
    [CoopMockMaster]::HostPort = $newPort
    Write-Output "Host NAT socket moved to $newPort; waiting for the client to follow."
    Wait-Marker $client "NAT client host moved remote=127\.0\.0\.1:$newPort" 60 | Out-Null
    $checks['Client re-locked onto the moved host'] = $true
    Wait-Marker $client 'NAT client host reachable again' 30 | Out-Null
    $movedLog = (Read-Log $client).Length

    Write-Output "Observing $Observe s after recovery."
    $end = [DateTime]::UtcNow.AddSeconds($Observe)
    while ([DateTime]::UtcNow -lt $end) { Assert-Alive; Start-Sleep -Seconds 2 }
    $after = (Read-Log $client).Substring($movedLog)
    $checks['No disconnect after recovery'] = -not ($after -match 'NetworkEvent type=(2|4) ')
    $checks['No new silence after recovery'] = -not ($after -match 'NAT client host silent')
} catch { $failure = $_.Exception.Message }
finally {
    foreach ($entry in ($entries | Sort-Object Role -Descending)) {
        if (-not $entry.Process.HasExited) { $entry.Process.Kill(); $entry.Process.WaitForExit() }
        if (Test-Path -LiteralPath $entry.EngineLog) { Move-Item -LiteralPath $entry.EngineLog -Destination $entry.Log -Force }
    }
    [CoopMockMaster]::Stop()
    [IO.File]::WriteAllLines((Join-Path $runRoot 'master.log'), [string[]][CoopMockMaster]::Requests)
}

foreach ($entry in $entries) {
    if (-not (Test-Path -LiteralPath $entry.Log)) { continue }
    Write-Output "role$($entry.Role) NAT lines:"
    Select-String -LiteralPath $entry.Log -Pattern '\[CrysisCoop\] NAT |NetworkEvent type=(2|4|11) ' | ForEach-Object { '  ' + $_.Line.Trim() }
}
foreach ($check in $checks.GetEnumerator()) { Write-Output ('{0} {1}' -f ($(if ($check.Value) { 'PASS' } else { 'FAIL' })), $check.Key) }
if ($failure) { throw "$failure Run: $runRoot" }
if ($checks.Values -contains $false) { throw "NAT test failed. Run: $runRoot" }
Write-Output "NAT test passed. Logs: $runRoot"
