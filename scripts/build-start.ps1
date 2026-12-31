# Builds Code/Start (avifil32.dll beside the game: Steam's PLAY opens the co-op) for one architecture and
# tries it with a stand-in for Crysis.exe and for the launcher. Needs a Visual Studio prompt of that architecture.
param([Parameter(Mandatory)][ValidateSet('x86', 'x64')][string]$Arch, [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference = 'Stop'
$source = (Resolve-Path (Join-Path $PSScriptRoot '..\Code\Start')).Path
New-Item -ItemType Directory -Path $Out -Force | Out-Null
$Out = (Resolve-Path $Out).Path
$work = Join-Path $Out 'work'
New-Item -ItemType Directory -Path $work -Force | Out-Null
function Run([string]$What) { if ($LASTEXITCODE -ne 0) { throw "$What failed ($LASTEXITCODE)." } }
Push-Location $work
try {
    & rc /nologo /fo start.res "$source\start.rc"; Run 'rc'
    $objects = @('start.res')
    if ($Arch -eq 'x64') { & ml64 /nologo /c /Fo pass64.obj "$source\pass64.asm"; Run 'ml64'; $objects += 'pass64.obj' }
    & cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /LD "$source\start.cpp" @objects "/Fe:$Out\avifil32.dll" /link "/DEF:$source\start.def" kernel32.lib user32.lib shell32.lib; Run 'cl'

    # The test loads things in the order of the real game (seen on the Ally): Crysis.exe -> CryGame.dll ->
    # CryAction.dll -> CrySystem.dll, which uses avifil32. Only CryAction calls GetProcAddress after that.
    $root = Join-Path $work 'game folder'
    $bin = Join-Path $root 'Bin'; $mod = Join-Path $root 'Mods\CrysisCoop\Bin64'
    New-Item -ItemType Directory -Path $bin, $mod -Force | Out-Null
    Set-Content system.cpp '#include <windows.h>
#include <vfw.h>
extern "C" __declspec(dllexport) int CreateSystemInterface() { AVIFileInit(); PAVIFILE file = 0; HRESULT r = AVIFileOpenA(&file, "none.avi", OF_READ, 0); AVIFileExit(); return FAILED(r) ? 42 : 1; }'
    Set-Content host.cpp '#include <windows.h>
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) { HMODULE m = LoadLibraryA("CryGame.dll"); if (!m) return 7; FARPROC f = GetProcAddress(m, "Run"); return f ? (int)f() : 8; }'
    foreach ($pair in @('game', 'CryAction.dll', 'Run'), @('action', 'CrySystem.dll', 'CreateSystemInterface')) {
        Set-Content "$($pair[0]).cpp" ('#include <windows.h>
extern "C" __declspec(dllexport) int Run() { HMODULE m = LoadLibraryA("' + $pair[1] + '"); if (!m) return 9; FARPROC f = GetProcAddress(m, "' + $pair[2] + '"); return f ? (int)f() : 10; }')
    }
    & cl /nologo /MT /LD game.cpp "/Fe:$bin\CryGame.dll"; Run 'cl game'
    & cl /nologo /MT /LD action.cpp "/Fe:$bin\CryAction.dll"; Run 'cl action'
    & cl /nologo /MT /LD system.cpp "/Fe:$bin\CrySystem.dll" /link vfw32.lib; Run 'cl system'
    & cl /nologo /MT host.cpp "/Fe:$bin\Crysis.exe" /link /SUBSYSTEM:WINDOWS user32.lib; Run 'cl host'
    Copy-Item "$bin\Crysis.exe" "$bin\CrysisSplitScreen.exe"
    Copy-Item "$Out\avifil32.dll" $bin
    # Stands in for the launcher: notes how it was started and ends with the code in code.txt.
    Set-Content standin.cs 'using System; using System.IO; class StandIn { static int Main(string[] a) { File.WriteAllText("ran.txt", string.Join(" ", a) + " " + Environment.CurrentDirectory); return int.Parse(File.ReadAllText("code.txt")); } }'
    & csc /nologo /target:winexe /out:standin.exe standin.cs; Run 'csc'
    $launcher = Join-Path $mod 'CrysisCoopLauncher.exe'
    function Try-Start([string]$What, [string]$Exe, [string[]]$Arguments, $LauncherCode, [int]$Expected, [bool]$LauncherRuns) {
        Remove-Item "$root\ran.txt", $launcher -ErrorAction SilentlyContinue
        if ($null -ne $LauncherCode) { Copy-Item standin.exe $launcher; Set-Content "$root\code.txt" $LauncherCode }
        $start = @{ FilePath = "$bin\$Exe"; PassThru = $true; WorkingDirectory = $root }
        if ($Arguments) { $start.ArgumentList = $Arguments }
        $process = Start-Process @start
        $null = $process.Handle
        if (-not $process.WaitForExit(60000)) { $process.Kill(); throw "${What}: it hangs." }
        $ran = Test-Path "$root\ran.txt"
        if ($process.ExitCode -ne $Expected -or $ran -ne $LauncherRuns) { throw "${What}: exit code $($process.ExitCode) (expected $Expected), launcher ran: $ran (expected $LauncherRuns)" }
        if ($ran) { $line = Get-Content "$root\ran.txt"; if ($line -notlike '-FromGame *game folder') { throw "${What}: launcher started wrongly: $line" } }
        Write-Host "OK  $Arch  $What"
    }
    # 42 = the normal game went on and avifil32's functions reached the real library.
    Try-Start 'PLAY opens the co-op' 'Crysis.exe' @() 0 0 $true
    Try-Start 'the launcher asks for the normal game' 'Crysis.exe' @() 10 42 $true
    Try-Start 'the launcher has shown an error' 'Crysis.exe' @() 11 0 $true
    Try-Start 'another mod' 'Crysis.exe' @('-mod', 'Other') 0 42 $false
    Try-Start 'the co-op mod was deleted' 'Crysis.exe' @() $null 42 $false
    Try-Start 'a window of the co-op' 'CrysisSplitScreen.exe' @() 0 42 $false
    $log = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Crysis SplitScreen\Start.log'
    if (-not (Test-Path $log)) { throw 'Start.log was not written.' }

    # The real launcher from there on, with stand-ins for the level builder and the game's window.
    Set-Content fake.cpp '#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#pragma comment(lib, "user32.lib")
static void Put(const std::string& file, const char* text) { if (FILE* f = fopen(file.c_str(), "wb")) { fputs(text, f); fclose(f); } }
static bool Is(const std::string& file) { return GetFileAttributesA(file.c_str()) != INVALID_FILE_ATTRIBUTES; }
int main(int count, char** args) {
    char path[1024]; GetModuleFileNameA(0, path, 1024);
    std::string root; int player = 0;
    for (int i = 1; i + 1 < count; ++i) { if (!strcmp(args[i], "-root")) root = args[i + 1]; if (!strcmp(args[i], "-split_player")) player = atoi(args[i + 1]); }
    if (player) Put(root + "\\aware.txt", IsProcessDPIAware() ? "yes" : "no");
    if (strstr(path, "Headless")) { Put(root + "\\CoopServer.log", "AI level ready role=0 server=1\n"); Sleep(120000); return 0; }
    if (player == 2 && !Is(root + "\\crashed.txt")) { Put(root + "\\crashed.txt", "1"); Sleep(4000); return 5; }   // crashes once
    if (player) { Sleep(player == 2 ? 5000 : player == 1 ? 50000 : 200000); Put(root + "\\left.txt", "1"); return 0; }
    if (strstr(path, "CoopLevels")) {
        const char* maps[] = {"CoopIntro", "CoopVillage", "CoopRescue"};
        printf("PLAN 3 11\n"); fflush(stdout);
        for (int i = 1; i <= 3; ++i) {
            printf("MAP_START %d 3 %s %d 11\n", i, maps[i - 1], i); fflush(stdout); Sleep(1500);
            printf("MAP_STAGE %d 3 %s 2 pack\n", i, maps[i - 1]); fflush(stdout); Sleep(1500);
            printf("MAP_DONE %d 3 %s 3.0\n", i, maps[i - 1]); fflush(stdout);
        }
        printf("DONE 3\n"); return 0;
    }
    Sleep(4000); return 0;
}'
    if ($Arch -eq 'x64') {
        & cl /nologo /MT fake.cpp "/Fe:fake.exe"; Run 'cl fake'
        $bin64 = Join-Path $root 'Bin64'; $modBin = Join-Path $root 'Mods\CrysisCoop\Bin64'
        New-Item -ItemType Directory -Path $bin64, $modBin -Force | Out-Null
        Copy-Item "$bin\*" $bin64 -Force
        foreach ($name in "$bin64\CrysisSplitScreen.exe", "$bin64\CrysisHeadlessServer.exe", "$modBin\CrysisCoopLevels.exe") {
            Copy-Item fake.exe $name -Force
            Set-Content -LiteralPath $name -Stream Zone.Identifier -Value "[ZoneTransfer]`r`nZoneId=3"   # as from a downloaded zip: no question may stop the start
        }
        $code = (Resolve-Path (Join-Path $PSScriptRoot '..\Code\Launcher')).Path
        & csc /nologo /target:winexe /platform:x64 /optimize+ /warn:4 "/win32manifest:$code\app.manifest" "/win32icon:$code\launcher.ico" "/out:$Out\CrysisCoopLauncher.exe" /r:System.dll /r:System.Core.dll /r:System.Drawing.dll /r:System.Windows.Forms.dll "$code\*.cs"; Run 'csc launcher'
        Copy-Item "$Out\CrysisCoopLauncher.exe" $launcher -Force
        Remove-Item (Join-Path (Split-Path $log) 'Launcher.log') -ErrorAction SilentlyContinue
        # Left behind by a player's window: the menu must not start on it.
        $savedCfg = Join-Path (Split-Path $log) 'Player1\game.cfg'
        New-Item -ItemType Directory -Path (Split-Path $savedCfg) -Force | Out-Null
        Set-Content $savedCfg "r_Fullscreen = 0`r`nr_Width = 1920`r`nr_Height = 540`r`nr_Gamma = 1.05"
        $process = Start-Process "$bin64\Crysis.exe" -PassThru -WorkingDirectory $root
        $null = $process.Handle
        $launcherLog = Join-Path (Split-Path $log) 'Launcher.log'
        for ($i = 0; $i -lt 60 -and -not ((Test-Path $launcherLog) -and (Select-String -Path $launcherLog -Pattern '2 of 3' -Quiet)); ++$i) { Start-Sleep -Milliseconds 500 }
        Start-Sleep -Milliseconds 400
        Add-Type -AssemblyName System.Windows.Forms, System.Drawing
        $size = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
        $picture = New-Object System.Drawing.Bitmap $size.Width, $size.Height
        [System.Drawing.Graphics]::FromImage($picture).CopyFromScreen(0, 0, 0, 0, $picture.Size)
        $picture.Save("$Out\first-start.png")
        $done = $process.WaitForExit(90000)
        Get-Content $launcherLog, $log
        if (-not $done) { $process.Kill(); throw 'The real launcher did not come to an end.' }
        if ($process.ExitCode -ne 0) { throw "With the real launcher: exit code $($process.ExitCode)." }
        foreach ($text in 'Recovery, 2 of 3', 'Game started', 'The game is over') { if (-not (Select-String -Path $launcherLog -Pattern $text -Quiet)) { throw "Launcher.log does not say '$text'." } }
        $saved = Get-Content $savedCfg
        if ($saved -notcontains 'r_Fullscreen = 1' -or $saved -contains 'r_Height = 540' -or $saved -notcontains 'r_Gamma = 1.05') { throw "game.cfg was not set for the menu: $saved" }
        Write-Host 'OK  x64  first start with the real launcher'

        # A whole game with four stand-in windows: one crashes and comes back, then everybody leaves.
        $data = Split-Path $log
        Get-ChildItem $data -Recurse -Include crashed.txt, left.txt | Remove-Item
        Remove-Item $launcherLog
        $process = Start-Process $launcher -PassThru -ArgumentList '-Players 4 -Chapter 2 -Pads 0,1,x,2 -KeyboardPlayer 3 -Difficulty 3'
        $null = $process.Handle
        $done = $process.WaitForExit(110000)
        Get-Content $launcherLog, "$data\session.cfg"
        if (-not $done) { $process.Kill(); throw 'The game with four stand-ins did not come to an end.' }
        if ($process.ExitCode -ne 0) { throw "The game with four stand-ins: exit code $($process.ExitCode)." }
        foreach ($text in 'Recovery \(CoopVillage\)', 'Player 2 dropped out \(code 5\)', 'Player 3: pad -1 \+ keyboard/mouse', 'Player 4: pad 2', 'Player 2 left', 'Player 1, the host, left') { if (-not (Select-String -Path $launcherLog -Pattern $text -Quiet)) { throw "Launcher.log does not say '$text'." } }
        if ((Get-Content "$data\Player1\aware.txt") -ne 'yes') { throw 'The game windows would be scaled by Windows.' }
        if (Get-Process CrysisHeadlessServer, CrysisSplitScreen -ErrorAction SilentlyContinue) { throw 'A program was left running.' }
        Write-Host 'OK  x64  four players: crash, return, leave'

        # Online co-op: the connection by itself, then two launchers in one game, two stand-in windows each.
        & csc /nologo /langversion:5 /out:online-test.exe /r:System.Core.dll "$PSScriptRoot\online-test.cs" "$code\Online.cs"; Run 'csc online-test'
        & .\online-test.exe; Run 'online-test'
        $env:SPLIT_NOPAUSE = '1'
        $games = Split-Path $data
        $first = Start-Process $launcher -PassThru -ArgumentList '-Host -Players 2 -Chapter 2 -TestData A -TestPads 0,1'
        $null = $first.Handle
        for ($i = 0; $i -lt 60 -and -not (Test-Path "$games\Crysis SplitScreen A\online.txt"); ++$i) { Start-Sleep -Milliseconds 500 }
        $joinCode = (Get-Content "$games\Crysis SplitScreen A\online.txt" -TotalCount 1).Split(' ')[0]
        $second = Start-Process $launcher -PassThru -ArgumentList "-Join $joinCode -Players 2 -KeyboardPlayer 2 -TestData B -TestPads x"
        $null = $second.Handle
        $done = $first.WaitForExit(150000) -and $second.WaitForExit(20000)
        Get-Content "$games\Crysis SplitScreen A\Launcher.log", "$games\Crysis SplitScreen A\session.cfg", "$games\Crysis SplitScreen B\Launcher.log", "$games\Crysis SplitScreen B\session.cfg"
        if (-not $done) { $first, $second | Where-Object { -not $_.HasExited } | Stop-Process; throw 'The online game with two launchers did not come to an end.' }
        if ($first.ExitCode -ne 0) { throw "The host's launcher: exit code $($first.ExitCode)." }
        foreach ($pair in @('A', 'player 3 joins from'), @('A', 'player 4 joins from'), @('A', 'Player 1, the host, left'), @('B', 'In the game as player 3, 4'), @('B', 'Player 4: pad 1 \+ keyboard/mouse'), @('B', 'The host has ended the game')) {
            if (-not (Select-String -Path "$games\Crysis SplitScreen $($pair[0])\Launcher.log" -Pattern $pair[1] -Quiet)) { throw "Launcher.log $($pair[0]) does not say '$($pair[1])'." }
        }
        if (-not (Select-String -Path "$games\Crysis SplitScreen A\session.cfg" -Pattern '^remote 12' -Quiet)) { throw 'The host does not tell its windows about players 3 and 4.' }
        if (Get-Process CrysisHeadlessServer, CrysisSplitScreen -ErrorAction SilentlyContinue) { throw 'A program was left running after the online game.' }
        Remove-Item Env:SPLIT_NOPAUSE
        Write-Host 'OK  x64  online: two launchers, two players each'
    }
} finally { Pop-Location }
