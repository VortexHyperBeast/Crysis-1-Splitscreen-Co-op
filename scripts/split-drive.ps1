# Runs the check list of a split-screen test build by itself, with four virtual pads (ViGEm).
#   powershell -ExecutionPolicy Bypass -File split-drive.ps1 -Crysis "<Crysis folder>" -ViGEm "<folder of Nefarius.ViGEm.Client 1.21.256>" -Group setup
# front (who has the keyboard, real F2, first click: needs a PC where the game's windows come to the front; all other groups feed keys and clicks into the game if not),
# Groups: setup, skips, scopes, session, start, all (these five), rifles (scopes of point 13), pictures (binoculars, 4 and 1 player),
# buttons (A and D-pad in the menu, many times), quit (BACK and START in the main menu do not end the game), hang (a window hangs while closing),
# pad (the keyboard player's pad goes off), faults (port taken, launcher killed, server stops three times),
# online (two launchers as two PCs, 3 free controller places: controls, revive, car, scene, leaving, wrong code, LEAVE GAME by the host),
# sync (four players from two launchers over a slow and lossy connection: server and windows compared; about 25 minutes), tour (the same
# through all chapters, about 45 minutes), far (how long the other windows show somebody at an old place; about 15 minutes), farsplit (the same in splitscreen, four players), long (30 minutes of play: drop-outs, memory, frame rate, traffic),
# back (four players started from the main menu, player 1 leaves by the game's Esc menu: the main menu comes back; about 4 minutes), light (four players, own and low shadows, a picture of each; 8 minutes; light.txt), lightback (the own level is back after a game with low shadows; 4 minutes), graphics (every window has player 1's graphics, also after changes; 2 players, 4 minutes),
# chapters (only changes the chapter, 14 times with four players: does every change keep more memory; about 30 minutes),
# chapters1 (the same with one player, 8 times; about 15 minutes), comeback (how long a player needs who comes back into a running online game, over three lines; about 12 minutes), starts (how every chapter begins for four players: nobody slides, falls or goes down; about 20 minutes), freshauto (the fresh start comes by itself when memory is low and only then, 2 players, 6 minutes), fresh, freshonline (the fresh start between chapters, 4 players; 12 minutes each), between (two launchers: windows that stay between two chapters come back, -Connection vpn; 10 minutes), stuck (two launchers over a made-up VPN: what keeps the guest's windows out of the mine; an answer, no check; up to 20 minutes), gates (two launchers: which chapters let a guest in, and a window that comes later; answers; 25 minutes), rate (the mine with and without delay and the engine's rate control; answers; 20 minutes), harbor (one player standing in Harbor: processor or graphics card; 5 minutes),
# endurance (four players through all chapters and back to the first: who drops out, loading times, frame rate, memory at rest and in play,
# per chapter; about 10 minutes each, -Levels chooses, -Minutes of play in each), enduronline (the same with two launchers, -Connection),
# speed (frame rate, stutter, loading, load on processor and graphics card with 1, 2 and 4 players, to compare two builds: speed.txt; 20 minutes),
# edge (the mission's edge on foot and by car: warning, time to turn round, damage, revive out there; 6 minutes, 2 controllers), edgeonline (the same
# by a guest with two launchers, -Connection),
# engine (what breaks a car: the ground, the test's moving, or the mod; 5 minutes, 2 controllers),
# controls (the CONTROLS page: buttons, hold, layouts, look speed, leave and come back, vehicle, keyboard keys; 10 minutes, 2 controllers),
# squad (the looks of the squad, not in the menu yet; 6 minutes, 2 controllers), names (own names, list of players, button names; 6 minutes), vehlist (every vehicle, seat and fixed gun of every chapter, written to vehicles.txt), vehicles (every kind: X, all seats, guns, drive, get out,
# windows compared), vehdeath (driver, gunner, passenger die; destroyed with the crew in it), vehback (leave the game in a seat and come
# back, window killed), seats (two press X together, 20 changes, the seat keys), latejoin (vehicles moved while somebody was away), guns (every
# kind of fixed gun). These take -Levels and -Players. count (vehicles and vehdeath with 1, 2 and 3 players), vehonline (the same with two
# launchers, -Connection home, vpn or far), onlinefaults (guest's window, host's server, guest's launcher killed; all four die),
# turret (tank, APC, hovercraft: one drives and looks around, the other has the turret; needs 2 free controller places; about 5 minutes per vehicle, ends when
# all three kinds had their turn), turretonline (the same with two launchers, -Connection),
# rumble (Onslaught: how long each pad vibrates at the start, while driving, firing, in the pause menu, down, at a level change; 5 minutes),
# hover (a VTOL keeps its height: let go, forward, turning, nose up and down, hit, at the ceiling; 2 controllers, 8 minutes),
# chat (the text chat with two launchers and in the lobby, docs/chat-check.md),
# onlinemenu (the ONLINE CO-OP menu by pad: HOST, waiting screen, CONTINUE, code, search, address), normal (the normal game with and without our files), steam (waits until PLAY is pressed in Steam).
# Results: Crysis\_splittest\drive-<time>\RESULTS.txt, one line per point: PASS, FAIL, LOOK (a picture to look at) or NOT RUN.
# Takes over mouse, keyboard and screen. It stops only game processes that began after it, and puts the co-op's
# settings and progress back at the end. The virtual pads take the free controller places; real controllers are left alone,
# but what needs more places than are free is NOT RUN.
param(
    [Parameter(Mandatory = $true)][string]$Crysis,
    [Parameter(Mandatory = $true)][string]$ViGEm,
    [ValidateSet('setup', 'front', 'skips', 'scopes', 'rifles', 'pictures', 'session', 'starts', 'freshauto', 'back', 'names', 'suit', 'squad', 'controls', 'buttons', 'quit', 'hang', 'pad', 'faults', 'online', 'onlinemenu', 'sync', 'far', 'farsplit', 'engine', 'speed', 'light', 'lightback', 'graphics', 'edge', 'edgeonline', 'tour', 'long', 'endurance', 'enduronline', 'chapters', 'chapters1', 'harbor', 'fresh', 'freshonline', 'between', 'stuck', 'gates', 'comeback', 'rate', 'vehlist', 'vehicles', 'vehdeath', 'vehback', 'vehonline', 'seats', 'latejoin', 'guns', 'turret', 'turretonline', 'rumble', 'hover', 'count', 'onlinefaults', 'chat', 'start', 'normal', 'steam', 'all')][string[]]$Group = @('all'),
    [string]$Out,
    [ValidateSet('village', 'rescue', 'harbor', 'tank', 'mine', 'core', 'ice', 'sphere', 'ascension', 'fleet')][string[]]$Levels = @(),
    [string[]]$Vehicles = @(),   # only these, as Civ_speedboat (the groups that go through one of each class)
    [ValidateRange(1, 4)][int]$Players = 4,
    [ValidateSet('home', 'vpn', 'far')][string]$Connection = 'vpn',
    [ValidateRange(2, 120)][int]$Minutes = 5
)
$ErrorActionPreference = 'Stop'
$Crysis = (Resolve-Path -LiteralPath $Crysis).Path
if (-not $Out) { $Out = Join-Path $Crysis ('_splittest\drive-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
# The library for the .NET Framework if the package has one, else the one for .NET Standard.
$library = Get-ChildItem -LiteralPath $ViGEm -Recurse -Filter 'Nefarius.ViGEm.Client.dll' |
    Sort-Object @{ Expression = { if ($_.DirectoryName -match '\\net4') { 0 } elseif ($_.DirectoryName -match 'netstandard') { 1 } else { 2 } } } | Select-Object -First 1
if (-not $library) { throw "Nefarius.ViGEm.Client.dll is not in $ViGEm" }
[void][Reflection.Assembly]::LoadFrom($library.FullName)
$references = @($library.FullName, 'System.dll', 'System.Core.dll', 'System.Drawing.dll', 'System.Windows.Forms.dll')
if ($library.DirectoryName -match 'netstandard') { $references += [Reflection.Assembly]::Load('netstandard, Version=2.0.0.0, Culture=neutral, PublicKeyToken=cc7b13ffcd2ddd51').Location }
Add-Type -Path (Get-ChildItem (Join-Path $PSScriptRoot 'split-drive') -Filter '*.cs' | ForEach-Object { $_.FullName }) -ReferencedAssemblies $references
if ($Group -contains 'all') { $Group = @('setup', 'skips', 'scopes', 'session', 'start') }
$driver = New-Object SplitDrive.Driver($Crysis, $Out)
$driver.Levels = [string[]]$Levels
$driver.Kinds = [string[]]$Vehicles
$driver.Count = $Players
$driver.Minutes = $Minutes
$driver.Connection = [Array]::IndexOf(@('home', 'vpn', 'far'), $Connection.ToLower())
exit $driver.Run([string[]]$Group)
