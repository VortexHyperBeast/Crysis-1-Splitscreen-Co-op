# Memory that grows with every chapter

## What is known (test179, group `chapters`, four windows and the server, 14 chapter changes, nobody dropped out)
- Every window keeps 41 to 56 MB more for each change, in a steady line; the server 7 MB. The campaign has 10 changes: about 2 GB more for four windows.
- The engine's own account (`engine=`) explains 2 to 5 MB a change. Textures, entities and scripts stay level from the second visit on.
- About 440 render meshes more every three changes. Their names are leftovers (a sound file, a picture): whoever made them is gone, they stayed. Our code and the SDK's game code never make render meshes, so the engine does. Whether the unmodified game does the same is not known, only likely.
- The meshes themselves are small (under 3 MB in all). That the graphics driver keeps far more for each is a guess; the server, which draws nothing, hardly grows.
- Nothing crashed with 14 changes in one session on the test handheld. Free memory there went down to 389 MB once and came back by itself.

## What the next build measures
- `split_test memory`: each heap (used and holes), pieces that belong to no heap (driver), kinds of meshes. `split_test memory free`: does tidying the heaps give anything back?
- `chapters1`: one player alone, to see whether the others, their suits or the medium textures matter.
- Holes in the heaps: tidy up after every chapter load, one call, nothing to see for players. Pieces of no heap: the driver holds them for meshes that the engine forgot; only a new start of the window helps.

## The fallback, NOT built
When the PC runs out of memory, a chapter begins with a fresh start of the server and all windows. The way exists: after a lost server the launcher already starts everything again at the chapter reached, with names, pads, places, suits and weapons (`team.cfg`), and players on other PCs come back by themselves.
1. The launcher looks once every 10 s at what Windows can still give (`GlobalMemoryStatusEx`, the limit with the page file, not only the free RAM). Below 2 GB it writes `fresh.txt` for the server.
2. `CCoopRules::EndLevel` finds it: weapons and the new chapter are written as now, then the server ends instead of `map ...`.
3. The launcher starts again as after a lost server, but with its own words ("Loading the next chapter") and without counting it as a failure.
4. Switch in the pause menu and `-FreshStart 0`. Never in the middle of a chapter.

Risks
- A load of about 24 s becomes an estimated 40 to 60 s, and the windows close for a moment: the launcher's picture has to cover the whole screen.
- Online, a guest whose launcher does not come back in time loses the place. Chat and votes of that moment are gone.
- Weapons, downed players and vehicles at the chapter's end: same state as CONTINUE, which is tested; the combination with a chapter change is not.
- A new start of everything is a bigger danger for the evening than 2 GB on a PC that has them. So: only below the limit, and built only if the measurement says that nothing smaller helps.
