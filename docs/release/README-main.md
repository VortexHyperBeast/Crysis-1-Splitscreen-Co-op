<p align="center">
  <img src="docs/images/banner.png" alt="Crysis Split-screen Co-op" width="100%">
</p>

<h1 align="center">Crysis Split-screen Co-op</h1>

<p align="center">
  <b>Play the whole Crysis (2007) campaign together on one PC.</b><br>
  2–4 players · one screen · Xbox pads (+ optional keyboard & mouse)
</p>

<p align="center">
  <a href="../../releases/latest"><img src="https://img.shields.io/github/v/release/VortexHyperBeast/Crysis-1-Splitscreen-Co-op?label=download&style=for-the-badge" alt="Download"></a>
  <a href="../../actions"><img src="https://img.shields.io/github/actions/workflow/status/VortexHyperBeast/Crysis-1-Splitscreen-Co-op/splitscreen.yml?style=for-the-badge&label=build" alt="Build"></a>
</p>

> **Status: public beta.** Tested by script on a ROG Ally at 1080p with 2, 3
> and 4 virtual pads, through all 11 chapters. Not yet played from start to
> finish by a full group of people. Please report bugs in [Issues](../../issues).

## Screenshots

<p align="center"><img src="docs/images/menu_2p.jpg" alt="The in-game SPLITSCREEN CO-OP setup screen with two players joined" width="100%"><br><em>The in-game setup screen.</em></p>

| 2 players, top/bottom | 2 players, side by side |
|---|---|
| ![2 players top/bottom](docs/images/shot_2p_horizontal.jpg) | ![2 players side by side](docs/images/shot_2p_vertical.jpg) |

| 3 players | 4 players |
|---|---|
| ![3 players](docs/images/shot_3p.jpg) | ![4 players](docs/images/shot_4p.jpg) |

## Features

- **Full campaign co-op**: all 11 chapters from Contact to Reckoning, with the
  team and its inventory carried across chapters.
- **Shared story**: cutscenes, dialogue, objectives and checkpoints stay in sync
  for everyone. A cutscene is skipped once every player
  has pressed B, Start or Back on their pad (F5 on the keyboard).
- **Revive**: lethal hits down a player instead of killing them; a teammate
  holds X (or F) next to them to revive them. The downed player sees a
  bleed-out timer.
- **Tougher enemies**: enemies take 25% more punishment for each extra player.
- **Vehicles together**: driver and gunner in tanks, the whole team in one
  truck, and a VTOL for each player in Ascension.
- **In-game setup**: a big SPLITSCREEN CO-OP button in the main menu. Every
  player presses START to join, and you pick the layout, keyboard & mouse,
  chapter, difficulty and subtitles on one screen. It remembers the chapter
  your team reached. Drag the pads between the views with the mouse, or with a
  pad's right stick and RT.
- **Quick to start**: any button skips the videos before the main menu, and
  START GAME starts with whoever has joined.
- **Drop in, drop out**: press START on a free pad in a running game to join.
  Leave from the pause menu; START brings you back with your weapons.
  Player 1 is the host: when they leave, the game ends for everyone.
- **Swap pads while playing**: drag them between the views in the pause menu.
- **Fits your screen**: the views follow the resolution Windows is set to, and
  text and HUD grow with it.
- **Split-screen layouts**: top/bottom, side by side, 3-way, or quarters.
- **One pad per player**: each player's view only listens to their own pad,
  with rumble on the right pad. One player can also use keyboard and mouse.
- **Your saves are safe**: every player gets their own profile; your
  single-player saves are never touched.
- **No game files included**: the co-op levels are built on your PC from your
  own copy of Crysis.

## Requirements

- Crysis (2007) **1.2.1 with its 64-bit files** (a `Bin64` folder)
- Windows 10 or 11 with DirectX 10
- 1 Xbox-compatible pad per player; keyboard and mouse for one player if you
  like. PlayStation pads need Steam Input or DS4Windows.
- About 1.3 GB of RAM per player

## Install

1. Download the zip from the [latest release](../../releases/latest).
2. Drag everything in it into your Crysis folder, the one that contains `Bin32`
   and `Bin64`. In Steam: right-click Crysis > Manage > Browse local files.
3. Press **PLAY** in Steam. If Steam asks what to start, pick **Play Crysis**; the
   second entry, which has no name, opens the co-op too.

That is all. The first start builds the co-op levels from your own game files.
That took about 10 seconds on a ROG Ally and can take a few minutes on a slow
disk; a progress screen shows how far it is. Then click
**SPLITSCREEN CO-OP** in the main menu; every player presses **START** to join.

No file of the game is replaced and nothing is downloaded.

**The normal Crysis:** hold **SHIFT** while you press PLAY.
That starts Crysis as it was before the mod; if it crashes on your PC without
the mod, it still crashes then.

**Already using c1-launcher?** Leave it as it is, with or without its launch option
in Steam: the mod does not replace its `Crysis.exe`. The co-op always runs in
DirectX 10, also with `-dx9` in the launch options.

### Uninstall

Delete `Mods\CrysisCoop`, `Bin32\avifil32.dll`, `Bin64\avifil32.dll`,
`Bin64\CrysisSplitScreen.exe`, `Bin64\CrysisHeadlessServer.exe` and
`README-SplitScreen.txt`. Player profiles are in
`Documents\My Games\Crysis SplitScreen`.

## Known limits

- All views share one monitor.
- CONTINUE starts at the beginning of the chapter your team reached.
- Barrels, crates and soldiers can't be picked up and thrown: the game switches
  that off in multiplayer, and co-op runs as multiplayer.
- Texture and gameplay mods for Crysis (such as Maximum Immersion or Enhanced
  Edition) are not tested with the co-op. After you install or remove one, the next
  start may build the co-op levels again. Every player's view loads its own
  textures, so large ones need a lot of video memory.

## Is it safe?

The code of the mod is on the development branch, and GitHub builds the download
from it. How the mod starts from Steam: Crysis uses a Windows library named
`avifil32.dll`, and Windows looks for it in the game's folder first. The small
one in this mod passes everything on to the real one, and opens the co-op when
`Crysis.exe` starts ([source](../../tree/claude/project-thread-dard4x/Code/Start)). The mod
does not contact the internet: its co-op server listens on your own PC only.

## How it works

Each player gets their own borderless game window in their part of the screen.
All windows join a co-op server running invisibly on the same PC, so AI,
physics and mission scripts run once and every player sees the same world.
Each window reads only its own pad and keeps running while another window has
the keyboard focus.

The campaign co-op itself comes from [CrysisCoop](https://github.com/Kroniver/CrysisCoop).
This project adds the split-screen layer on top: `Code/SplitScreen.cpp`
(window regions, per-pad input, focus handling, lobby auto-start) and the
launcher in `Code/Launcher/`.

## Building

The code lives on the development branch
[`claude/project-thread-dard4x`](../../tree/claude/project-thread-dard4x);
`main` holds this page and official releases. Every push to the development
branch is built by GitHub Actions and published as a test pre-release with the
`.pdb` in the zip. Add `[skip ci]` to a commit message to skip the build. To build locally, see
[Docs/CrysisCoop-README.md](../../blob/claude/project-thread-dard4x/Docs/CrysisCoop-README.md).

## Credits

- **[CrysisCoop](https://github.com/Kroniver/CrysisCoop)** by Kroniver and
  contributors: the networked campaign co-op this mod is built on (MIT).
- **[c1-launcher](https://github.com/ccomrade/c1-launcher)** and
  **[c1-mod-sdk](https://github.com/ccomrade/c1-mod-sdk)** by ccomrade.
  Two files of c1-launcher v8 are included, unchanged, with its author's
  permission: they run the game windows and the co-op server.
- **Crytek** for Crysis and the CryENGINE 2 Mod SDK.

## Licence

- Original CrysisCoop code and this project's own code: [MIT](LICENSE).
- Files derived from or compiled against the CryENGINE 2 Mod SDK, including the
  released binaries, are under the
  [CryENGINE 2 Mod SDK licence](LICENSE-CryENGINE2-SDK.txt): non-commercial,
  and a licensed copy of Crysis is required.
- Other third-party parts: [THIRD_PARTY.md](THIRD_PARTY.md).

Free, non-commercial fan mod. This site is not endorsed by or affiliated with
Crytek or Electronic Arts. Trademarks are the property of their respective
owners. Game content copyright Crytek.
