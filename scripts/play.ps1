# Manual play for the user: installs the latest build if it changed, asks for a chapter,
# starts the headless server the way Create Game does and opens windowed clients that
# join it. The players press READY in the lobby; closing every client stops the server.
param([ValidateRange(1, 4)][int]$Players = 2, [int]$Width = 1280, [int]$Height = 720,
    [ValidateRange(1, 4)][int]$Difficulty = 2, [ValidateRange(1024, 65533)][int]$Port = 64087,
    [string]$Chapter)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
$gameRoot = Join-Path $repoRoot 'runtime\game'
$server = $null
try {
    if (Get-Process -Name Crysis,CrysisHeadlessServer,CrysisDedicatedServer,Editor,EditorLauncher -ErrorAction SilentlyContinue) {
        throw 'Oyun, sunucu veya editor zaten acik. Once onlari kapatin.'
    }
    if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP portu $Port kullanimda." }
    # The chapter list is the menu's own (CCoopMenu Starts): id, map, server flags.
    $starts = @(Select-String -LiteralPath (Join-Path $repoRoot 'Code\CoopMenu.cpp') -Pattern '^\s*\{ "(\w+)", "(\w+)", "([^"]+)" \},' |
        ForEach-Object { $g = $_.Matches[0].Groups; [pscustomobject]@{ Id = $g[1].Value; Map = $g[2].Value; Flags = $g[3].Value; Source = ($g[3].Value -split ' ')[0] -replace '^-coop_' } })
    if (-not $starts) { throw 'Bolum listesi Code\CoopMenu.cpp icinde bulunamadi.' }

    $start = $null
    while (-not $start) {
        if (-not $Chapter) {
            Write-Output ''
            for ($i = 0; $i -lt $starts.Count; ++$i) { Write-Output ('{0,3}. {1,-11} {2}' -f ($i + 1), $starts[$i].Id, $starts[$i].Source) }
            $Chapter = Read-Host "`nBolum secin (numara veya ad, orn. 1 ya da island)"
        }
        $choice = $Chapter.Trim()
        $Chapter = $null
        $index = 0
        if ([int]::TryParse($choice, [ref]$index)) { if ($index -ge 1 -and $index -le $starts.Count) { $start = $starts[$index - 1] } }
        else { $start = $starts | Where-Object { $choice -in $_.Id, $_.Source, $_.Map } | Select-Object -First 1 }
        if (-not $start) { Write-Host "Gecersiz secim: $choice" -ForegroundColor Yellow }
    }
    $lobby = [array]::IndexOf($starts, $start)

    & (Join-Path $PSScriptRoot 'install.ps1') -IfNeeded
    # Build the maps here, in view: each game start runs the generator behind a black
    # window, and a prompt or error it raises there stays hidden.
    Write-Output 'Bolumler kontrol ediliyor...'
    & (Join-Path $gameRoot 'Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe') --game $gameRoot
    if ($LASTEXITCODE -ne 0) { throw "Bolum ureteci basarisiz oldu (kod $LASTEXITCODE)." }

    # The server command line of CCoopMenu (Create Game), minus the internet
    # announcement and router port mapping a local game does not need.
    $serverRoot = Join-Path $repoRoot 'runtime\play_server'
    New-Item -ItemType Directory -Path $serverRoot -Force | Out-Null
    $serverLog = Join-Path $serverRoot 'CoopServer.log'
    Remove-Item -LiteralPath $serverLog -ErrorAction SilentlyContinue
    $serverArgs = @('-root', ('"' + $serverRoot + '"'), '-mod', 'CrysisCoop', '-coop_ai', '-coop_quietlog') + ($start.Flags -split ' ') +
        @('-coop_lobby', "$lobby", '-coop_difficulty', "$Difficulty", '-userpath', ('"' + $serverRoot + '"'), '-logfile', 'CoopServer.log',
        '+con_restricted', '0', '+g_startFirstTime', '0', '+sv_port', "$Port", '+sv_lanonly', '1', '+sv_cheatprotection', '0',
        '+sv_gamerules', 'InstantAction', '+sv_maxplayers', '4', '+g_timelimit', '0', '+coop_upnp', '0', '+coop_nat', '0',
        '+map', ('"' + $start.Map + ' x"'))
    Write-Output "Sunucu baslatiliyor: $($start.Id) ($($start.Map))..."
    $server = Start-Process -FilePath (Join-Path $gameRoot 'Bin64\CrysisHeadlessServer.exe') -ArgumentList $serverArgs -WorkingDirectory $gameRoot -WindowStyle Hidden -PassThru
    # As the menu: join once the server has loaded the level.
    $deadline = [DateTime]::UtcNow.AddSeconds(180)
    $ready = $false
    while (-not $ready) {
        if ($server.HasExited) { throw "Sunucu kapandi. Kayit: $serverLog" }
        if ([DateTime]::UtcNow -gt $deadline) { throw "Sunucu 180 saniyede hazir olmadi. Kayit: $serverLog" }
        Start-Sleep -Seconds 2
        if (Test-Path -LiteralPath $serverLog) {
            $stream = [IO.File]::Open($serverLog, 'Open', 'Read', 'ReadWrite')
            try { $ready = (New-Object IO.StreamReader $stream).ReadToEnd().Contains('AI level ready role=0 server=1') } finally { $stream.Dispose() }
        }
    }

    Write-Output 'Sunucu hazir, oyuncular baglaniyor...'
    $clients = @()
    foreach ($player in 1..$Players) {
        $launchArgs = @('-mod', 'CrysisCoop', '-dx10', '+r_Fullscreen', '0', '+r_Width', "$Width", '+r_Height', "$Height")
        if ($player -gt 1) {
            $profile = Join-Path $repoRoot "runtime\user_play$player"
            New-Item -ItemType Directory -Path $profile -Force | Out-Null
            $launchArgs += @('-userpath', ('"' + $profile + '"'), '-logfile', "Play$player.log", '+g_startFirstTime', '0', '+name', "Oyuncu$player")
        }
        $launchArgs += @('+connect', '127.0.0.1', "$Port")
        $clients += Start-Process -FilePath (Join-Path $gameRoot 'Bin64\Crysis.exe') -ArgumentList $launchArgs -WorkingDirectory $gameRoot -PassThru
        if ($player -lt $Players) { Start-Sleep -Seconds 3 }
    }
    Write-Output ''
    Write-Output 'Lobi acilinca her pencerede READY deyin. Pencereler arasinda Alt+Tab ile gecin.'
    Write-Output "Sunucu kaydi: $serverLog"
    Write-Output 'Bu pencereyi acik birakin: tum oyun pencereleri kapaninca sunucuyu kapatir.'
    while (@($clients | Where-Object { -not $_.HasExited }).Count) {
        if ($server.HasExited) { Write-Host 'Sunucu kapandi.' -ForegroundColor Yellow; break }
        Start-Sleep -Seconds 2
    }
} catch {
    Write-Host "HATA: $($_.Exception.Message)" -ForegroundColor Red
    $null = Read-Host 'Kapatmak icin Enter'
    exit 1
} finally {
    # Clients are left open: after a server crash their screens show what happened.
    if ($server -and -not $server.HasExited) { $server.Kill(); $server.WaitForExit() }
}
