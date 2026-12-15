CRYSIS CO-OP

A cooperative modification for Crysis (2007): up to four players play the
entire single-player campaign together, over LAN or the internet.

All 11 campaign missions are playable:
CONTACT, RECOVERY, RELIC, ASSAULT, ONSLAUGHT, AWAKENING, CORE, PARADISE LOST,
EXODUS, ASCENSION and RECKONING.

REQUIREMENTS
- Crysis 1.2.1, 64-bit (Steam, GOG or EA App version).
- C1-Launcher (64-bit): https://github.com/ccomrade/c1-launcher/releases
  Replaces Crysis.exe in the Bin64 folder and provides CrysisHeadlessServer.exe.
  Required to host co-op games.

INSTALLATION
- Extract the archive contents into your Crysis root directory.
  After extraction, the "Mods\CrysisCoop" folder and "PlayCrysisCoop.cmd" file
  should be located next to your "Bin64" folder.

FIRST LAUNCH
- The mod automatically generates co-op level files from your own licensed
  game files on your PC. This happens only once and takes just a few seconds.
  If the game is installed in Program Files, Windows may prompt for administrator
  permissions.
- If the game is updated or a new mod version is installed, levels are
  automatically regenerated.

HOW TO PLAY
- Launch the game with "PlayCrysisCoop.cmd" (or Bin64\Crysis.exe -mod CrysisCoop -dx10).
- Host: go to Multiplayer > LAN Game > Create Game. Select the campaign
  mission, difficulty (Easy, Normal, Hard, Delta) and options (Friendly Fire,
  kill feed, password). Click CREATE GAME.
- Join: use CONNECT on the same screen with the host's IP address, or pick
  the game from Multiplayer > Internet Game.
- The game begins as soon as all players click READY in the lobby.
- Downed players can be revived by their teammates.
- In ONSLAUGHT, two players share driver and gunner seats of a tank.
  With four players, the team starts with two tanks.
- In ASCENSION, each player pilots their own VTOL aircraft.
- The host server may prompt for Windows Firewall access on first launch.
- Internet games connect without port forwarding in most cases. If joining
  fails, the host can forward UDP port 64087 on their router.

UNINSTALLATION
- Delete the "Mods\CrysisCoop" folder and "PlayCrysisCoop.cmd" file.

LICENSE & DISCLAIMER
- Original CrysisCoop source code is licensed under the MIT License (LICENSE.txt).
- Files derived from or compiled against the CryENGINE 2 Mod SDK are governed by
  the CryENGINE 2 Mod SDK Limited License Agreement (LICENSE-CryENGINE2-SDK.txt)
  and are NOT MIT-licensed. See THIRD_PARTY.md for full dependency notices.
- This project is a non-commercial, fan-made modification for Crysis (2007).
  It is not endorsed by or affiliated with Crytek or Electronic Arts.
  Trademarks are the property of their respective owners.
  Game content copyright Crytek GmbH.
