# Memory that grows with every chapter

## What is known (test179, group `chapters`, four windows and the server, 14 chapter changes, nobody dropped out)
- Every window keeps 41 to 56 MB more for each change, in a steady line; the server 7 MB. The campaign has 10 changes: about 2 GB more for four windows.
- The engine's own account (`engine=`) explains 2 to 5 MB a change. Textures, entities and scripts stay level from the second visit on.
- About 440 render meshes more every three changes. Their names are leftovers (a sound file, a picture): whoever made them is gone, they stayed. Our code and the SDK's game code never make render meshes, so the engine does. Whether the unmodified game does the same is not known, only likely.
- The meshes themselves are small (under 3 MB in all). That the graphics driver keeps far more for each is a guess; the server, which draws nothing, hardly grows.
- Nothing crashed with 14 changes in one session on the test handheld. Free memory there went down to 389 MB once and came back by itself.

## Group chapters1 on test181 (one player, 8 changes, three visits to the same chapter)
- It grows with one player as well: 2317, 2632, 2795 MB (54 a change); the server 1. So not the other windows, suits or medium textures.
- Tidying the heaps gives back 32 MB once: no help. Holes are 115 MB of the 477.
- Blocks in use: heap 00 (the one of Windows itself) +102 MB in 156,000 blocks; on the server +25 blocks. Our code takes its memory from the engine's heap (04), so these come from drawing: Direct3D or the graphics driver, most likely for things the engine never gave back.
- The meshes that pile up are all of one kind, "OcclusionProxy": 282, 717, 1152, that is 435 every three chapters, and their names are garbage, so their objects are gone. Small themselves; what Direct3D keeps for them is not known.

## What the next build measures (group chapters1 again)
- `block;` lines: who made the blocks of each heap (the class address at a block's beginning names the program file).
- `split_test memory drop`: takes the forgotten OcclusionProxy meshes away and measures before and after. If that gives much back and nothing breaks, it becomes the repair at every chapter change.

## The fallback, WRITTEN, never run (compiled only)
When the PC runs out of memory, a chapter begins with a fresh start of the server and all windows, the way that a lost server takes already, with names, pads, places, suits and weapons (`team.cfg`). Players on other PCs come back by themselves.
1. The launcher looks every 10 s at what Windows can still give (`GlobalMemoryStatusEx`, page file included). Below 1 GB three times in a row: `fresh.txt`.
2. `CCoopRules::EndLevel` asks `SplitScreen::FreshStart`: chapter and weapons are written, then `fresh-go.txt`.
3. The launcher ends the server and starts everything at that chapter ("Loading the next chapter with a fresh start..."), not counted as a fault. Should it not answer, the server ends itself and is started again as after a fault.
4. Off for now: `-FreshStart 0` (default) = never, 1 = when memory runs out, 2 = every time (group `fresh`, 2 players, 10 minutes). Never inside a chapter.

Risks
- A load of about 24 s becomes an estimated 40 to 60 s, and the windows close for a moment: the launcher's picture has to cover the whole screen.
- Online, a guest whose launcher does not come back in time loses the place. Chat and votes of that moment are gone.
- Weapons, downed players and vehicles at the chapter's end: same state as CONTINUE, which is tested; the combination with a chapter change is not.
- A new start of everything is a bigger danger for the evening than 2 GB on a PC that has them. So: only below the limit.
- Only the host's PC is looked at; a guest's PC that runs out of memory is not helped.
