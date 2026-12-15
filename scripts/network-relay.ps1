$ErrorActionPreference = 'Stop'
function Start-CoopRelay([string]$RunRoot, [int]$Port, [int]$Delay, [double]$Loss, [int]$Jitter = 0, [double]$Reorder = 0, [ValidateRange(1,4)][int]$Routes = 2) {
    if ($Port -gt 65535 - $Routes) { throw 'Relay needs a free port above the server port for each client.' }
    foreach ($relayPort in 1..$Routes | ForEach-Object { $Port + $_ }) {
        if (Get-NetUDPEndpoint -LocalPort $relayPort -ErrorAction SilentlyContinue) { throw "Relay port $relayPort is in use." }
    }
    $node = (Get-Command node -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
    $launchArgs = @(('"' + (Join-Path $PSScriptRoot 'udp-relay.mjs') + '"'),"$Port","$Delay",
        $Loss.ToString([Globalization.CultureInfo]::InvariantCulture),('"' + $RunRoot + '"'),"$Jitter",
        $Reorder.ToString([Globalization.CultureInfo]::InvariantCulture),"$Routes")
    $process = Start-Process -FilePath $node -ArgumentList $launchArgs -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $RunRoot 'relay.stdout') -RedirectStandardError (Join-Path $RunRoot 'relay.stderr')
    $null = $process.Handle
    $relay = [pscustomobject]@{Process=$process;StatsPath=(Join-Path $RunRoot 'relay.json');StopPath=(Join-Path $RunRoot 'relay.stop');RunRoot=$RunRoot;Forced=$false}
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    do {
        if ($process.HasExited) { throw 'UDP relay exited before readiness.' }
        if (Test-Path -LiteralPath (Join-Path $RunRoot 'relay.ready')) { return $relay }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $deadline)
    Stop-CoopRelay $relay
    throw 'UDP relay readiness timed out.'
}
function Set-CoopRelayBlackout($Relay, [ValidateRange(1,4)][int]$Role, [bool]$Active) {
    $control = Join-Path $Relay.RunRoot "relay.blackout-$Role"
    if ($Active) { [IO.File]::WriteAllText($control, 'drop both directions') }
    else { Remove-Item -LiteralPath $control -ErrorAction SilentlyContinue }
    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    do {
        if ($Relay.Process.HasExited) { throw 'Relay exited during blackout control.' }
        $stream = [IO.File]::Open($Relay.StatsPath, 'Open', 'Read', [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
        $reader = [IO.StreamReader]::new($stream)
        try { $stats = $reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() }
        if ($stats.Routes."$Role".BlackoutActive -eq $Active) { return $stats }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $deadline)
    throw 'Relay did not acknowledge blackout control.'
}
function Stop-CoopRelay($Relay) {
    if (-not $Relay -or $Relay.Process.HasExited) { return }
    [IO.File]::WriteAllText($Relay.StopPath, 'stop')
    $null = $Relay.Process.WaitForExit(5000)
    if (-not $Relay.Process.HasExited) { $Relay.Forced=$true; $Relay.Process.Kill(); $Relay.Process.WaitForExit() }
}
