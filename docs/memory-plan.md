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

## chapters1 on test182 (one player, textures on high)
- Taking away 1,056 forgotten meshes gave 39 MB, and Direct3D's objects did not get fewer: not the cause.
- Windows' heap holds Direct3D objects (688 bytes, class in d3d11.dll) and blocks of the AMD driver that grow in step: about 6,450 more after every three chapters, each with a block of 4 KB and some smaller ones, together about 44 MB. That is 16,407 objects at the first visit, 22,892 at the second, 29,471 at the third. Somebody makes them for each chapter and never gives them back.
- It slows down: +428 MB after the first three changes, +137 after the next three.

## chapters1 on test184: who leaves the Direct3D objects behind (third and last try)
- Every object was noted with its kind and callers (`Code/SplitTrace.cpp` in commit 2907c71, taken out again). Between the second and the third visit: 6,573 objects more, and 6,409 of them are constant buffers of a few dozen bytes, all made by one function of the engine's renderer (`CryRenderD3D10.dll+b5c2e`, `+b5cbb`, `+b5d48`). It is called while materials are loaded (`Cry3DEngine.dll+157abb`, `+155d1c`, and the renderer's own `+1a8609`). So the engine most likely forgets a material's constant buffers when it takes the material down. Seen: who makes them and that they stay. Not seen: the place that should give them back.
- They account for about 44 of the 127 MB between these two visits. The rest is spread out; 76 larger vertex buffers (20 MB) are the next biggest part.
- No small repair: the fault is inside the engine's own file. Giving the buffers back from outside means noting every one in every game and proving that nobody uses it any more; one mistake is a crash, for about a third of the growth. Not done.
- Giving empty heap space back to Windows brought 48 MB once in 16 ms. It does not slow the growth, so it is not called at chapter changes.
- The fresh start below is the answer. An idea for later, if somebody wants more: find the place in the renderer that takes a material down.

## The fallback, on by default since the build after test185
test182, group `fresh` with two players: two changes of two PASS, every program new, 45 s each, weapons and ammo the same. Since then the group has four players with own names, suits and one changed button, each one's controls tried, one player down and one gone at the chapter's end; `freshonline` = the same with a guest's launcher. On test185 `freshonline` passed 4 of 4 and `fresh` 3 of 4 (the FAIL: players push each other in Harbor's narrow cabin, the test's own). All of these asked for the restart (`-FreshStart 2`); the automatic start was seen on test187 (`freshauto` 2 of 2): it comes by itself below the limit (raised for the test) and stays away with enough memory.
When the PC runs out of memory, a chapter begins with a fresh start of the server and all windows, the way that a lost server takes already, with names, pads, places, suits and weapons (`team.cfg`). Players on other PCs come back by themselves.
1. The launcher looks every 10 s at what Windows can still give (`GlobalMemoryStatusEx`, page file included). Below 1 GB three times in a row: `fresh.txt`.
2. `CCoopRules::EndLevel` asks `SplitScreen::FreshStart`: chapter and weapons are written, then `fresh-go.txt`.
3. The launcher ends the server and starts everything at that chapter ("Loading the next chapter with a fresh start..."), not counted as a fault. Should it not answer, the server ends itself and is started again as after a fault.
4. `-FreshStart 0` = never, 1 (default) = when memory runs out, 2 = every time (group `fresh`, 2 players, 10 minutes). Never inside a chapter.
5. The players read why (the owner's wish): "Starting the next chapter", below it "Restarting the game to free up memory", over everything until the server is ready (`FreshNotice`), then in each player's part of the screen until their window is there (`FreshWindows`). A guest's launcher is told by the host (flag 8 of `Wire.Status`), closes its windows at once with the same notice ("The host is restarting the game...") and opens them when the host's server takes players (`FollowFreshStart`). Compiled only; `fresh` and `freshonline` take two pictures of it each time.

Risks
- A load of about 24 s becomes an estimated 40 to 60 s, and the windows close for a moment: the launcher's picture has to cover the whole screen.
- Online, a guest whose launcher does not come back in time loses the place. Chat and votes of that moment are gone.
- Weapons, downed players and vehicles at the chapter's end: same state as CONTINUE, which is tested; the combination with a chapter change is not.
- A new start of everything is a bigger danger for the evening than 2 GB on a PC that has them. So: only below the limit.
- Only the host's PC is looked at; a guest's PC that runs out of memory is not helped.
