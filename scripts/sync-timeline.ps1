# Writes from the sync.txt files of two launchers on one PC when somebody was off in a window (split-drive/Timeline.cs). No game needed.
#   powershell -ExecutionPolicy Bypass -File sync-timeline.ps1 -A "<Crysis SplitScreen A>" -B "<Crysis SplitScreen B>" -Out timeline.txt -Also "Townhall_Leader|School_Inside_2"
param([Parameter(Mandatory = $true)][string]$A, [Parameter(Mandatory = $true)][string]$B, [string]$Out = 'timeline.txt', [string]$Also = '')
$ErrorActionPreference = 'Stop'
Add-Type -Path (Join-Path $PSScriptRoot 'split-drive\Timeline.cs') -ReferencedAssemblies 'System.dll', 'System.Core.dll'
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
$paths = "$A\Server\sync.txt", "$A\Player1\sync.txt", "$A\Player2\sync.txt", "$B\Player1\sync.txt", "$B\Player2\sync.txt"
"$([SplitDrive.Timeline]::Write($Out, [string[]]('server', 'w1', 'w2', 'w3', 'w4'), [string[]]$paths, $Also)) lines in $Out"
