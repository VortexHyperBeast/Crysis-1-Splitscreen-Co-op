# Changelog

Test builds from test58 on, in plain words. "Tested" means checked on the ROG Ally (2 players, virtual pads) unless noted. "Not tested" means built but not yet run.

## test66 (building)
- **Teammate tags, second try.** The first version of the tags did not show on the Ally. Now bigger: player colour, P-number, distance and a health bar on a dark plate, projected by the mod itself, with a log line to see why a tag is skipped. Not tested.
- **Credits** no longer get "PRESS RT TO RESPAWN" drawn over them when a player is dead as the scene ends. Not tested.
- **Wipe with players at zero health in aircraft:** a player stuck dead (health set to 0 by a script, so the normal death never ran) is freed from the seat and, after 14 s, gets the normal death so the restart can finish. This did not work in test65; the new step is not tested. A real death (aircraft destroyed) already recovered fine.

## test64 (and the end of the campaign)
- **Campaign ending.** After the last cutscene of Reckoning the credits roll full screen for everyone, then the windows close and the main menu comes back. A pad A press or a click skips the credits. Tested (A on pads); mouse skip not tested.
- **Menu crash after a split game fixed.** The menu could crash on start because the players' windowed setting was saved in the same profile. The launcher now repairs it. Tested.
- **Not tested yet:** a pilot who dies seated in an aircraft is freed from it so the team restart can finish.

## test61
- **Ascension restart loop fixed.** After a team wipe near the growing sphere the aircraft now restarts outside it, facing away. Tested.

## test60
- **Awakening:** a blur left behind after skipping the prisoner scene clears itself. Tested.

## test59
- Fire (click) closes the objectives map for the keyboard player too while dead. Tested.
- Locked vehicles show no ENTER prompt; guns on hidden vehicles hide with them. Tested.

## test58
- **Cutscenes:** after a scene every player's window comes back (they no longer stay behind the desktop). Tested.
- The black bars at the start of a chapter no longer count as a cutscene, so you can move. Tested.
- **Relic:** the day clock stops at 17:30 instead of running into the night. Tested.

## Earlier builds
- Pad layout for every player: left-stick click sprints, B crouches (hold for prone), LB binoculars, no push-to-talk.
- Fullscreen cutscenes: one view per monitor, then back to split-screen.
- Team fail states: when the whole team must fail (Paradise kill zone, Exodus jeeps), everyone restarts from the last save.
- Join name is "Player", suit state replays to late joiners and respawned players, Harbor and Exodus fixes.
