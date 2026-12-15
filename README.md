# Crysis 1 Split-screen Co-op

Local split-screen co-op for the whole Crysis (2007) campaign: 1-4 players on
one PC, on one monitor or several, each with their own Xbox pad (one player
can use keyboard and mouse).

> **Status: early prototype.** Test builds are on the
> [Releases](../../releases) page as pre-releases.

## How it works

Each player gets their own borderless game window in their part of the screen
(top/bottom, side by side, quarters, or one per monitor). All windows join a
co-op server running in the background on the same PC, so the campaign,
cutscenes, AI and checkpoints stay shared. Each window only reads its own pad;
the windows of players without the keyboard keep running in the background.

The networked campaign co-op comes from
[CrysisCoop](https://github.com/Kroniver/CrysisCoop) (MIT). This repository
adds the split-screen layer: `Code/SplitScreen.cpp` (window region, per-pad
input, focus handling, lobby auto-start) and the launcher in `Mod/SplitScreen/`.

## Install and play

See [README-SplitScreen.txt](Mod/SplitScreen/README-SplitScreen.txt).
Requires Crysis 1.2.1 64-bit and DirectX 10. No game files are shipped: the
co-op levels are built on your PC from your own copy of the game.

## Building

GitHub Actions builds every push (`.github/workflows/splitscreen.yml`) and
publishes a test pre-release with the PDB in the zip. Add `[skip ci]` to a
commit message to skip the build. The upstream build instructions are in
[Docs/CrysisCoop-README.md](Docs/CrysisCoop-README.md).

## Credits and licences

- [CrysisCoop](https://github.com/Kroniver/CrysisCoop) by Mücahit Yurtlu and
  contributors: MIT ([LICENSE](LICENSE)).
- [c1-mod-sdk](https://github.com/ccomrade/c1-mod-sdk) by ccomrade; CryENGINE 2
  Mod SDK by Crytek: [LICENSE-CryENGINE2-SDK.txt](LICENSE-CryENGINE2-SDK.txt)
  (non-commercial, needs a licensed copy of Crysis).
- [c1-launcher](https://github.com/ccomrade/c1-launcher) by ccomrade: downloaded
  by the launcher from its official release page, not included here.
- See [THIRD_PARTY.md](THIRD_PARTY.md) for the rest.

Non-commercial fan mod. Not endorsed by or affiliated with Crytek or Electronic
Arts.
