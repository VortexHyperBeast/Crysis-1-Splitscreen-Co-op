<p align="center">
  <img src="docs/images/banner.png" alt="Crysis Split-screen Co-op" width="100%">
</p>

<h1 align="center">Crysis Split-screen Co-op</h1>

<p align="center">
  <b>Play the whole Crysis (2007) campaign together on one PC.</b><br>
  2–4 players · one monitor or several · Xbox pads (+ optional keyboard & mouse)
</p>

<p align="center">
  <a href="../../releases"><img src="https://img.shields.io/github/v/release/VortexHyperBeast/Crysis-1-Splitscreen-Co-op?include_prereleases&label=download&style=for-the-badge" alt="Download"></a>
  <a href="../../actions"><img src="https://img.shields.io/github/actions/workflow/status/VortexHyperBeast/Crysis-1-Splitscreen-Co-op/splitscreen.yml?style=for-the-badge&label=build" alt="Build"></a>
</p>

> **Status: early test builds.** Tested so far on a ROG Ally: 2, 3 and 4
> players in Contact and Relic, with the in-game setup screen. There is no
> official release yet; test builds are on the [Releases](../../releases)
> page as pre-releases. Expect bugs, and report them in [Issues](../../issues).

## Screenshots

<p align="center"><img src="docs/images/menu_2p.jpg" alt="The in-game SPLITSCREEN CO-OP setup screen with two players joined" width="100%"><br><em>The in-game setup screen: pads join with A.</em></p>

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
  for everyone. Any player can vote to skip a cutscene (F5, or Back on a pad).
- **Revive**: lethal hits down a player instead of killing them; teammates can
  revive them.
- **Vehicles together**: driver and gunner in tanks, the whole team in one
  truck, and a VTOL for each player in Ascension.
- **In-game setup**: the big SPLITSCREEN CO-OP button in the main menu (or F2, or BACK + START on a pad).
- **Drop in, drop out**: press START on a free controller to join a running game; leave from the pause menu.
- **Swap controllers while playing**: pause menu, SPLITSCREEN CO-OP, move a controller to another view.
  Each player presses A to join, and you pick the layout, keyboard & mouse,
  chapter and difficulty on one screen.
- **Split-screen layouts**: top/bottom, side by side, 3-way, quarters, or one
  player per monitor.
- **One pad per player**: each player's view only listens to their own pad,
  with rumble on the right pad. One player can also use keyboard and mouse.
- **Your saves are safe**: every player gets their own profile; your
  single-player saves are never touched.
- **No game files included**: the co-op levels are built on your PC from your
  own copy of Crysis.

## Requirements

- Crysis (2007) **1.2.1, 64-bit**: Steam, GOG or EA App
- Windows 10 or 11 with DirectX 10
- 1 Xbox-compatible pad per player (XInput); keyboard and mouse optional
- About 1.3 GB of RAM per player

## Install

1. Download the newest zip from [Releases](../../releases).
2. Extract it into your Crysis folder (the folder that contains `Bin64`).
3. Run **`PlaySplitScreen.cmd`**. The game starts in its main menu.
4. Click the big **SPLITSCREEN CO-OP** button on the right (or press **F2**, or **BACK + START** on a pad).
   Every player presses **START** to join (X leaves), then pick the screen layout,
   who gets keyboard & mouse, the chapter and difficulty, and choose **START GAME**.
   The game reopens with one window per player.

The first start downloads [c1-launcher](https://github.com/ccomrade/c1-launcher)
v8 from its official release page and builds the co-op levels from your game
files, so it takes a few minutes.

### Quick start without the menu

Options after `PlaySplitScreen.cmd` skip the menu and start straight away, for
example `PlaySplitScreen.cmd -Players 3 -Chapter Relic`:

| Option | What it does |
|---|---|
| `-Players 2`–`4` | Number of players (default 2) |
| `-Layout Horizontal` | Top/bottom (default) |
| `-Layout Vertical` | Side by side |
| `-Layout Monitors` | One player per monitor |
| `-Chapter 1`–`11` or a name | Contact, Recovery, Relic, Assault, Onslaught, Awakening, Core, Paradise, Exodus, Ascension, Reckoning |
| `-Difficulty 1`–`4` | Easy, Normal, Hard, Delta (default 2) |
| `-KeyboardPlayer 0`–`4` | Who also gets keyboard and mouse (default 1, 0 = nobody) |
| `-Pads 0,1` | Which pad each player uses (default: player N gets pad N-1) |
| `-SoundPlayer1Only` | Only player 1's view plays sound |

### Uninstall

Delete `Mods\CrysisCoop`, `PlaySplitScreen.cmd`, `README-SplitScreen.txt`,
`Bin64\CrysisSplitScreen.exe` and `Bin64\CrysisHeadlessServer.exe`. Player
profiles are in `Documents\My Games\Crysis SplitScreen`.

## How it works

Each player gets their own borderless game window in their part of the screen.
All windows join a co-op server running invisibly on the same PC, so AI,
physics and mission scripts run once and every player sees the same world.
Each window reads only its own pad and keeps running while another window has
the keyboard focus.

The campaign co-op itself comes from [CrysisCoop](https://github.com/Kroniver/CrysisCoop).
This project adds the split-screen layer on top: `Code/SplitScreen.cpp`
(window regions, per-pad input, focus handling, lobby auto-start) and the
launcher in `Mod/SplitScreen/`.

## Building

The code lives on the development branch
[`claude/project-thread-0bwplt`](../../tree/claude/project-thread-0bwplt);
`main` holds this page and official releases. Every push to the development
branch is built by GitHub Actions and published as a test pre-release with the
`.pdb` in the zip. Add `[skip ci]` to a commit message to skip the build. To build locally, see
[Docs/CrysisCoop-README.md](../../blob/claude/project-thread-0bwplt/Docs/CrysisCoop-README.md).

## Credits

- **[CrysisCoop](https://github.com/Kroniver/CrysisCoop)** by Kroniver and
  contributors: the networked campaign co-op this mod is built on (MIT).
- **[c1-launcher](https://github.com/ccomrade/c1-launcher)** and
  **[c1-mod-sdk](https://github.com/ccomrade/c1-mod-sdk)** by ccomrade.
  c1-launcher is downloaded from its own release page and is not included here.
- **Crytek** for Crysis and the CryENGINE 2 Mod SDK.

## Licence

- Original CrysisCoop code and this project's own code: [MIT](LICENSE).
- Files derived from or compiled against the CryENGINE 2 Mod SDK, including the
  released binaries, are under the
  [CryENGINE 2 Mod SDK licence](LICENSE-CryENGINE2-SDK.txt): non-commercial,
  and a licensed copy of Crysis is required.
- Other third-party parts: [THIRD_PARTY.md](THIRD_PARTY.md).

Non-commercial fan mod. Not endorsed by or affiliated with Crytek or Electronic
Arts. Crysis is a trademark of Crytek GmbH.
