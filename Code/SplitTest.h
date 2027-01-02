#pragma once

#include <IGameRulesSystem.h>

class CCoopRules;

// Automatic test helpers, only with -split_test on the command line (CrysisCoopLauncher.exe -TestHelpers).
// Without it nothing here is registered or runs. On the server they are console commands, written to
// Documents\My Games\Crysis SplitScreen\Server\commands.txt; answers go to the server log as [SplitTest]:
//
//   split_test status                    players, health, suit energy, vehicles, protection
//   split_test objectives                the level's active objectives
//   split_test finish                    completes active objectives one after another, from the outputs the level completes them with,
//                                        then leaves the level: walks everyone into the exit, else reports it as entered, else starts the ending scene
//   split_test enter <trigger>           puts everyone in the area that the trigger watches
//   split_test stop                      stops finish and shoot
//   split_test next <level>              ends the chapter at once and goes to village, rescue, harbor, tank, mine, core, ice, sphere,
//                                        ascension or fleet with the weapons carried now; the one being played starts anew
//   split_test end                       what leads to the level end: graph nodes, trigger names, positions, token values
//   split_test fire <entity> <node> <port>  activates one output port of a node in that entity's graph
//   split_test scenes                    the level's cutscenes
//   split_test scene <name>              starts one, from the output that starts it in the level
//   split_test down|kill|revive <player> a lethal hit; a death without going down; back on their feet
//   split_test hit <player> <damage>     a plain hit without a shooter, with the suit's energy at 0 so that health shows it
//   split_test protect <player>          down, back up, then hits after 0.5 s and 4 s; logs what each one did
//   split_test shoot <player> [seconds] [enemy]  puts an armed enemy in front of a player, who then attacks by its own AI
//                                        in a player's log 3 s after its death: "ENEMY <name> in this window: health=..."; every hit: "enemy hit"
//   split_test open <player>             on flat open ground, looking along it: before "shoot", so that no rock stands between the two
//   split_test ride <player>             seats a player in a ground vehicle more than 60 m from the respawn point
//   split_test speed <player>            once a second for 10 s, in the server log and the driver's own: vehicle, speed, engine,
//                                        the input it was given (throttle, steer, brake) and what its physics use (pedal, handbrake, awake)
//   split_test flat <player>             the same on flat open ground: the nearest empty car is put there and the player into its driver seat
//   split_test input <entity> <node> <port>  activates one input port of a node; Reckoning's item swap: input FG_StartStuff 595 Trigger
//   split_test swap <n> <n>              these two players' windows ask for the same swap of their pads in the same moment; Launcher.log then
//                                        shows one "moved the pads" and one "request refused (the pads had just changed)"
//   split_test subtitle on|off           every window shows a test subtitle until it is switched off
//   split_test front <player> <teammate> [degrees] [metres]  both on flat open ground, the teammate 6 m (or that many) in front of the player and in view,
//                                        [degrees] to the right of the middle (28 = beside the pause menu's panel)
//   split_test weapon <player> [class]   a gun (FY71 without a class) on the floor 1.2 m in front of the player where they stand, and the view
//                                        turned to it after 1.5 s. Then press X. "[SplitTest] LOOK" in the player's log says whether the window
//                                        can pick it up from there, "[SplitTest] WATCH" in the server's what the server puts into the hands
//   split_test attach <player> <class>   SniperScope, AssaultScope: put on the weapon in the hands, if they carry it (team.cfg). The
//                                        player's log then has "[SplitTest] SIGHT <gun> sight=<class> zoomed=<0|1>" at every change
//   split_test grenade <player>          three frag grenades, and WATCH. A tap of Y (shorter than 0.5 s) throws one when it is let go
//   split_test ladder <player> [n] [x y] puts the player at the foot of the nearest ladder within 600 m of them (or of x y; n = the n-th nearest),
//                                        facing it. Harbor: ladder 1 1 2274 2819, Awakening: ladder 1 1 2628 2206. X = grab it,
//                                        left stick forward = climb. WATCH shows ladder=1, then the weapon that comes back
//                                        Barrels, crates and soldiers can't be picked up or thrown in multiplayer, so there is no test for it
//   split_test goto <player> <x> <y> <z> [yaw]  moves a player on foot, on the floor below that point (up to 5 m), with the view turned;
//                                        yaw in degrees: 0 = +y, 90 = -x, 180 = -y, 270 = +x. Starts WATCH and LOOK
//   split_test gun <player>              for a player in a vehicle, 12 s, in the server log and the player's own ("[SplitTest] GUN"): the seat's
//                                        weapons with their aim angles, shots and ammo. Presses by itself: 1-4 s right stick + RT on the pad,
//                                        5-8 s the same given straight to the vehicle, 9-11 s LT for the seat's second weapon. Only the second moves the gun = the pad bindings are at fault
//   split_test suit <player> korean|american|prophet|psycho|jester|aztec  as if that player had chosen this suit in the pause menu (not saved)
//   split_test vehicles                  every vehicle ("VEHICLE"), each of its seats ("VSEAT") and every fixed gun ("MOUNT") of the level as it is now
//   split_test place <id> [crew]         that empty vehicle to flat open ground, a boat to open water, near to where it stood; <id> from "vehicles";
//                                        crew = also with people in it, to have an aircraft on the ground again; spot = 25 m of room will do
//   split_test beside <player> <id> [side] [gap] [seat]  the player on foot beside a vehicle or gun, looking at it: side 0 right, 1 left, 2 behind,
//                                        3 in front, 4 where that seat is; with a seat beside the hull there, not beside the edge of the box
//   split_test safe 1|0|edge             edge = enemies do not hurt players, the mission's edge does. 1 = neither enemies nor the mission's edge (ForbiddenArea.lua) hurt players, but the edge is logged ("edge hit"); falls and
//                                        crashes still hurt
//   split_test border <player> [car]     where the mission's edge can be crossed on dry open ground: the player on foot 8 m inside it, looking
//                                        out, or at the wheel of the nearest empty car 10 to 40 m inside. Forward = over the edge
//   split_test edge <player>             the areas of the mission's edge ("EDGE"): settings now, who is on their lists, whether the player is inside
//   split_test seat <player> <id> <seat> straight into that seat, out of any other first; several players at once. Answer "SEAT Player2 ... ok=1"
//   split_test stands <player> <id>      after getting out: "STANDS" says whether they are inside the vehicle's outline, touch it, how high above a floor
//   split_test fired <player> [seconds]  counts what a player on foot fires, a fixed gun as well: "FIRED Player2 weapon=... mounted=1 shots=12"
//   split_test hurt <id>                 breaks its engine by about a third (the original's VTOLs sank from then on)
//   split_test wreck <id>                destroys the vehicle with everybody in it
//   split_test back <player|all> <after> <hold>  holds BACK on that player's pad, <after> seconds from now, for <hold> seconds
//   split_test sync <seconds>            the server and every window write what they have, five times a second, to sync.txt beside their log
//                                        (Server, PlayerN): players, soldiers, vehicles; once a second doors, items on the floor, objectives.
//                                        All with the same clock of this PC; split-drive.ps1 compares the files. 0 = stop
//   split_test aim <player> <seconds>    turns the player's view to the enemy of "shoot" again and again, so that their own shots hit
//   split_test keys                      26 s of real key presses and mouse moves in the keyboard player's window (it must be in front): walk,
//                                        turn, fire, jump, map open and closed, F (into a car nearby, or out of the one they sit in), W, turn, fire,
//                                        F again, Esc menu open and closed. Every player's log ("[SplitTest] KEYS") shows once a second what
//                                        their own window received and did; the last line sums up. Pad players must show keyboard=0 mouse=0
// The mouse in the menus is tested by the window itself, with a file of one line, "click <place>", "drag <place> <place>" or
//   "key <esc|enter|f2|l|up|down|left|right>":
//   ...\Crysis SplitScreen\mouse.txt (main menu) or ...\Player1\mouse.txt (the keyboard player's running game). Places: button, start, cancel,
//   player1-4, pad1-4 (setup screen or the pause menu's page), or x,y in 800x600. Answer "[SplitTest] MOUSE" in Menu.log / PlayerN.log
// In a player's log: "[SplitTest] PAUSE ..." = the pause menu's state, buttons and commands.
namespace SplitTest
{
bool Enabled();
// What a vehicle ran into and what hit it, for the "CAR" lines (SplitTestCars.inc).
void CarKnock(const IGameRules::SGameCollision& event);
void CarHit(const HitInfo& hit, const char* type);
float CarSeen(EntityId vehicle);
void UpdateCars();   // server and windows, every frame
void Init();
void Shutdown();
// Server, every frame.
void Update(CCoopRules& rules);
// Server and clients: the vehicle that this player rides in goes to the log for 10 s.
void Speed(const char* player);
// Client: the named player's view turns to a point. what: "<x> <y> <z> [entity name]", an item that they are to pick up.
void Look(const char* player, const char* what);
void Enemy(const char* name);
void UpdateLook();
void UpdateSpeed();
void Gun(const char* player);
void UpdateGun();
// Clients: the keyboard player's window presses keys, every window logs what reached it.
void Keys();
void UpdateKeys();
// Client: the pad of the named player (or "all") holds BACK. times: "<after> <hold>" in seconds.
void HoldBack(const char* player, const char* times);
// Server and clients, every 30 s: "[SplitTest] FRAMES" = frame rate, slowest frame, entity count, script memory.
// Clients also: "[SplitTest] HANDS" = the weapon in this player's hands, at every change.
// The first time also "[SplitTest] SETTINGS" = what this window draws and plays, to compare the players' windows.
void UpdateFrames();
void Sync(float seconds);
void Memory(const char* name);   // SplitMemory.cpp
void JoinSync(CCoopRules& rules, int channel);
void UpdateSync(CCoopRules& rules);
}
