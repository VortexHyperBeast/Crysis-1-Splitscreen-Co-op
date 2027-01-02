# Coverage and gaps, build test159 (f88a694), 2026-12-31

Written from reading only: code, change log, history, check lists and the driver groups. Nothing was built or run for this.
"Script" = a group of `scripts/split-drive.ps1` checks it. "Helper" = done earlier on the test handheld with `split_test` commands, not repeated by a group.
test159's own results were not in when this was written. Left out because they are being written now: name panel, lobby, XBOX / PLAYSTATION buttons, controls page.

## 1. Vehicles

**Correction, 2026-12-31 17:45Z:** the project memory records that on 2026-12-16 (test34) 16 vehicle types with all seats and exits beside the vehicle, fixed guns, ladders, grenades and rockets passed in splitscreen. I had missed that. So "no evidence" and "never" in the splitscreen column below mean "not since test34, about 125 builds ago", not "never". The online column stays as it is.

The levels are not in the repo, so which chapter has which vehicle must come from the game itself. The first script check (section 5) writes that list.

| Vehicle | Splitscreen | Online Co-op | Gap |
|---|---|---|---|
| Civilian car (2 seats) | Script: `farsplit` (4P, drive and ride). Helper: Harbor, brakes in the pause menu | Script: `online`, `sync`, `far`, `long` (drive and ride) | Dying in it, a wreck, 1P |
| LTV / jeep with gun | Helper: Exodus ride with 2P and 4P (test82 to 102), AI drives | Never by name; `flat` takes whatever empty car is nearest | **Player as driver plus player at the gun, all seats** |
| Truck | No evidence | No evidence | **All** |
| Tank | Helper: Onslaught, two tanks, 4P, drive, aim, fire, get back in (test86, 107) | Never (`tour` loads Onslaught but only moves the pads) | **Online: gunner's view and shots; 3P with one tank half empty** |
| APC / anti-air vehicle | No evidence of a player in one | Never | **All** |
| Boats (speedboat, patrol boat) | No split-screen test found. Upstream has a probe for `Boat_Cove2` (driver and gunner, 2 players); no result is recorded | Never | **All. Also bug B1** |
| Helicopter | Only as enemy or in scenes (Harbor) | Same | Script must show whether any level has one a player can enter |
| VTOL (Ascension) | Helper: 4P, wipe with four pilots recovers | Never (`tour` loads it, pads move) | **Online flight, shots, a pilot who dies alone, leave and return** |
| Fixed guns (not on vehicles) | Hidden with their vehicle (test59). No firing test by a player found | Never | **Use, fire, let go, die at it, two players on one gun** |

Seats, for every vehicle above:

| Action | State |
|---|---|
| Get in as driver | Script puts the player there directly; the X press at the driver's door is only in the older helper rounds |
| Get in as passenger (X) | Script, car only |
| Gunner seat | Helper, tank and Exodus LTV only |
| Changing seats inside | **No evidence, neither pad nor keyboard** |
| Get out | Script presses X, car only; the place of getting out is not judged |
| Get out while driving, in water or in the air | Never |
| Die in a seat | Ascension wipe only; one player alone was listed as not tested |
| Vehicle destroyed with people in it | Never |
| Leave the game in a seat and return | Helper: Onslaught only |
| Pause menu while driving | Helper: car. Not for boat or VTOL (the VTOL is released, not braked) |

## 2. Other features

| Feature | Splitscreen | Online | Players |
|---|---|---|---|
| Setup screen, pads, layout | Script `setup` | Script `onlinemenu` | 1 to 4 / 2 to 4 |
| Skip vote | Script `skips` | Script `online`, `sync` | 2 to 4 |
| Leave, return, CONTINUE, next chapter | Script `session` | Script `online`, `onlinemenu` | mostly 2 to 4 |
| Quit, hang, lost pad, server stops | Script `quit` `hang` `pad` `faults` | Host killed: script. **Host's server restarts with guests in: no check** | |
| Revive, down, bleed out | Helper | Script `online`, `sync` (failed at 120 ms with 3 % loss on test158) | 4 |
| Team wipe | Helper | **Never** | 4 |
| Shooting, grenades | Helper | Script `online`, `sync` | 4 |
| Ladder, gun pickup, items | Helper (test124 to 128) | Items compared; ladder and pickup never | |
| Suit modes | Seen in play | Compared, but no script changes the mode | |
| Scopes, binoculars | Script `rifles`, `pictures` | Never (same windows, low risk) | 1, 4 |
| Swimming, drowning | Solo water helper (test92) | Never | |
| Airstrike, gauss rifle | Helper | Never | 4 |
| Zero gravity (Core) | Chapter passed with `finish` | `tour` loads it | 4 |
| All chapters | Chain with `finish`, no real fights | `tour` written, result open | 4 |
| Exactly 3 players | A few rounds, no chapter chain | Never as a whole | **3P is the thinnest count** |
| 1 player | Contact and wipes | Host alone, waiting for others: menu only | |
| Two real PCs, VPN, firewall | - | **Never** (planned) | |
| Look of 1440p / 4K | 1440p in logs, 4K calculated | Same | |
| Full playthrough by people | **Never** | **Never** | |

## 3. Bugs and weak places in the code

Ranked. "Sure" is about the code, not about how often a player meets it.

| # | What the player sees | Where | Sure | Fix | Check |
|---|---|---|---|---|---|
| B1 | A boat somebody moved stays at its old place for anyone who joins later. The place is sent only after 3 s within 0.1 m and almost no turning; a boat on waves may never be that still. | `Code/CoopRules.cpp` `SendParkChecks` | Code yes, waves not measured | Wider limits for boats (about 1.5 m), or send all moved places once to whoever joins | Move a boat, let player 4 rejoin, compare |
| B2 | Someone sits in another seat than the server thinks (looks like passenger, is gunner), and nothing repairs it. The server sends the seat number, but the window compares only the vehicle's name. | `Code/CoopRules.cpp` `CheckOwnSeat` | Yes | Compare the seat number too, with the same "three times in a row" | Change seats over a lossy line |
| B3 | Team in a boat or aircraft, one dies: they return at the last save, maybe far across water, alone. | `Code/CoopRules.cpp` about 3854 | Yes, by design | Give them a free seat in the team's vehicle (`FreeTeamVehicle` exists), else beside it | Boat ride, kill the passenger |
| B4 | Dying in any seat is final: no DOWN, no revive, nothing explains it. | `Code/CoopRevive.cpp` `DownPlayer` ("linked") | Yes, by design | Put them out beside a standing ground vehicle and down there, or a line "IN A VEHICLE YOU CANNOT BE REVIVED" | Kill in car, tank, boat, VTOL |
| B5 | A driver alone cannot fire the mounted gun, on every difficulty; the original allows it on Easy and Normal. Hits 1 player and the odd one of 3. | `Code/CoopGame.cpp` `ApplyVehicleRules` | Yes, on purpose | Allow it while no other player is in the vehicle; else say so in the README | 1P in an LTV |
| B6 | Host presses HOST and sees nothing happen, because Windows' firewall question may be behind the full-screen window. | Waiting screen texts, `Code/SplitOnline.h` | Text missing: yes. Hidden question: not tried | One line on the waiting screen: "WINDOWS MAY ASK: ALLOW ACCESS" | On a PC without the rule |
| B7 | In the waiting screen holding B for 1 s ends the game for everybody, without a question. | `Code/SplitMenu.cpp` `DrawGathering` | Yes | Ask once if a guest is in | `onlinemenu` |
| B8 | A short START in the waiting screen can be missed at a low frame rate. | same | Likely | Use the press watcher of the pause menu | 50 ms presses at 10 fps |
| B9 | Host's server crashes: it starts again counting only the host's own players, so the chapter can begin before the guests are back. | `Code/Launcher/Launcher.cs` `RecoverServer` (`m_players = playing.Length`) | Code yes, effect not tried | Wait for the guests too, up to a minute | Kill the server with 2 + 2 players |
| B10 | PCs with different co-op levels or another launcher can join each other; only `CrysisCoop.dll` is compared. | `Code/Launcher/Online.cs` `Build` | Yes | Add the launcher's and the level builder's version | Two versions |
| B11 | "The game is full" although the connection broke while joining. | `OnlineGuest.Take`, `JoinHost` | Yes | Tell "no answer" from "no place" | Loss 100 % while joining |
| B12 | While the connection is broken, a join or leave on the guest's PC stops its launcher for about 3 s. | `OnlineGuest.Ask` | Yes | Fewer tries in the running game | `sync` breaks |

On test159 `farsplit` did not show the 40 s fault with the old splitscreen bandwidth, only about 1.5 s instead of 0.5 s; whether test153 gets the fix is open.

Splitscreen release: the fix for people and cars at old places (`sv_bandwidth`, 83dffe6, and parked cars, 3a5d66f) is on the online branch. If `farsplit` confirms the fault, test153 should not be released without it.

Checked and fine: the made-up delay and loss exist only with `-TestHelpers`, players cannot get them. Late joiners get visibility, objectives, materials, music, locks, scenes and dialogs. A dead player still linked to a seat is freed by the respawn after some tries. Guests wait while the host's server starts again.

## 4. As a player would see it

| What is odd or missing | Proposal |
|---|---|
| Setup says PLAYER 1 on the guest's PC, in the game they are 2 to 4 | The new names solve it; show the real number once joined |
| Guests are not told chapter and difficulty | Lobby (being written) |
| CONTINUE exists only for the host, and starts at the chapter's beginning | Say both in one line under the entry |
| Splitscreen and online keep separate progress | One line in the online menu |
| No help on seats: who can shoot, how to change seats | Hint for some seconds after getting in: seat name, button to change, button to leave |
| Changing seats with a pad: no binding found in our files | Find out in the game; if there is none, add one |
| "PRESS START TO COME BACK" online, but the place may be taken | Say "IF A PLACE IS FREE" |
| Broken connection: the game just stands still | "CONNECTION LOST, WAITING..." with seconds (idea already noted) |
| Objects and soldiers cannot be picked up, though the original teaches it | Known-limits line in README; hide the hint |
| "Hold [Mouse 3]" shown to pad players | Replace the text for pads |
| Pads page opened by keyboard cannot be used with the arrows | Add arrows, or show "USE THE MOUSE" |

## 5. Script checks to add, in this order

All ten are written on branch claude/project-thread-24f0ju, none has run in the game yet: `vehlist` (1), `vehicles` (2), `vehdeath` (3), `vehback` (4), `vehonline` (5), `seats` (6), `latejoin` (7), `guns` (8), `count` (9), `onlinefaults` (10). Left out: Contact, and doors in `latejoin`.

1. **`vehicles list`**: for each chapter write class, name, movement type, every seat (driver, gunner, passenger, locked) and fixed guns to a file. New command, e.g. `split_test vehicles`. This decides the rest.
2. **`vehicles`** (splitscreen, 4P): for one vehicle of every class: get in by X at the door, fill every seat, drive 100 m (boats on water, VTOL in Ascension), each gun fires (`split_test gun`), every window has the same vehicle, seat and place (`sync` comparison), everybody gets out and stands on the ground or swims, not inside or below. `ride` and `flat` take ground vehicles only and need a class name and water.
3. **`vehicles death`**: driver dies, gunner dies, vehicle destroyed with all in it, then respawn within 30 s, holding the own weapon.
4. **`vehicles rejoin`**: driver and passenger leave and return while standing and while driving; one window killed.
5. **`vehicles online`**: 2 to 4 again with two launchers at 5 ms, 40 ms with 1 %, 120 ms with 3 %.
6. **`seats`**: change seats 20 times, two players want the same seat in the same moment (compare seat numbers, B2).
7. **`latejoin`**: move a car, boat and tank, break doors, then player 4 joins: everything where the server has it (B1).
8. **`guns`**: every kind of fixed gun: use, fire, let go, die at it, second player tries it.
9. **`count`**: groups 2 and 3 with 1, 2 and 3 players (B5).
10. **`online faults`**: host's server killed with guests in, all four die, guest's window killed in a seat (B9).

Take a chapter once, run all its vehicles there, then go on: `split_test next` already loads the chapters.
