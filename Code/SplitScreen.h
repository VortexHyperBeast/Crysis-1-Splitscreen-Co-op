#pragma once

// Local split-screen: each player runs one client window of the co-op mod on
// the same PC. The launcher (Code/Launcher) starts the
// headless server and one client per player, and tells each client on its
// command line which screen region and which input devices are its own:
//
//   -split_player <n>        1-based player number (turns split-screen on)
//   -split_rect <x,y,w,h>    borderless window region in desktop pixels
//   -split_pad <n>           XInput pad 0-3 this player owns, or -1 for none
//   -split_kbm               this player also owns the keyboard and mouse
//   -split_mute              silence this window (audio from other players only)
//
// The server takes -split_players <n>: the lobby starts by itself once that
// many players have joined, so nobody has to press READY.
struct SInputEvent;
namespace SplitPads { struct Raw; }
namespace SplitPlayers { struct List; }

namespace SplitScreen
{
// Called from CreateGame, before the game initializes: installs the input
// and focus hooks.
void Init();
// Called every frame: keeps the window borderless in its region.
void Update();
bool Enabled();
// The split-screen menu setting: teammate tags and edge markers (off by default).
bool TeammateTags();
void SetTeammateTags(bool on);
int Player();
// The number of the folder with this player's settings: their number, or another one in online co-op,
// where the host gives out the numbers and every PC has its own folders.
int Profile();
// The folder with the settings and the files shared with the launcher, or "".
string DataFolder();
// The pad this window reads, or -1 for keyboard and mouse only.
int Pad();
// The pad stops vibrating now: a level starts to load, the game ends. It may again once the player is back in the game.
void QuietPad();
// Server: players the lobby waits for before it starts by itself, or 0. Follows the team once
// players drop in and out.
int AutoStartPlayers();
// Who plays which part of the screen with which pad, right now. The launcher keeps it in
// session.cfg (WriteSession in Code/Launcher) and changes it when somebody drops in or
// out, or when a window asks for it; every window and the server follow it while they run.
struct TeamPlayer { bool in = false; int pad = -1; int x = 0, y = 0, w = 0, h = 0; };
struct Team
{
    int seq = 0;               // 0 = no file yet
    int keyboard = 0;          // the keyboard player, 1-based
    int layout = 0;            // 0 top/bottom, 1 side by side, 2 monitors
    int joining = 0;           // a player whose window is being opened, 1-based
    int sound = 0;             // the only player with sound, 1-based; 0 = all of them
    unsigned connected = 0;    // pads that are on, one bit each
    int online = 0;            // online co-op: 1 = this PC is the host, 2 = it plays in another PC's game
    bool begin = false;        // online, host: the host pressed START, the game may begin
    unsigned remote = 0;       // players on other PCs (online co-op), one bit each
    TeamPlayer players[4];
};
const Team& CurrentTeam();
// Asks the launcher for other pads (index per player, -1 = none) or another two-player layout.
bool RequestPads(const int (&pads)[4]);
bool RequestLayout(int layout);
// Online co-op, host: everybody is here, the game may begin.
bool RequestBegin();
// Server: false while an online game waits for the host's START.
bool MayBegin();
// What just changed in the team, for a few seconds. Returns how visible it is, 0..1.
float Notice(string& text);
// Pad turning speed: split-screen views count as 16:9 whatever their shape.
void AspectViewport(int& width, int& height);
// A cutscene skip vote is on screen (called every frame while it is).
void NoteSkipVote();
// Every frame, with whether a skip vote runs: true when this player pressed B, START or BACK in a scene. Those
// buttons do nothing else in the game then, and a press that lasts past the scene is let go first.
bool TakeSkipPress(bool vote);
bool InSkipScene();
// Back belongs to the skip vote: during it and for 2 s after.
bool BackReserved();
// The player's own pad has these buttons down right now (XINPUT_GAMEPAD_* mask).
bool PadButtonDown(unsigned short mask);
// The player's own pad: the button they fire with is down (RT, unless they changed it).
bool PadFire();
// The player's pad was there and is gone (never for the keyboard player).
bool PadLost();
bool NoInput();   // this player has no pad that is on, and not the keyboard either
// The connection to the co-op server ended (EDisconnectionCause).
void OnDisconnected(int cause);
void OnClosing();
bool KbmFire();
bool KbmSkip();
// A cutscene takes the player's control: one window per monitor shows it full size.
void SetCinema(bool scene);
bool CinemaOn();
bool OwnGameInFront();                         // another player's window of this launcher's game is in front
bool Behind();                                 // another window lies over this one (a scene)
void UpdateBackHold();
// Server: the text of team.cfg beside progress.cfg = what each player carried into the chapter (CCoopRules::KeepTeamInventory).
// Real time in seconds, from this window's first look at the clock (then 1000, so that 0 stays "never"). The engine's own
// clock counts from the PC's start, as far as is known, and goes through a float: after twelve days without a restart (sleep and
// Windows' fast start do not reset it) that has steps of an eighth of a second, too coarse for held buttons and for pictures that move.
float Seconds();
void StopWatchingVars();   // before the console outlives us
bool SaveText(const string& path, const string& text);   // a settings or save file: the old one or the new one, never half of it
void ServerLoads(const char* map);   // server: the next chapter begins to load; the windows wait for it with patience
bool FreshStart(const char* map);   // server, at a chapter's end: true = the launcher starts everything again in the next one
void WriteTeam(const string& text);
string ReadTeam();
// Test helper: BACK counts as held on this window's pad, from after seconds on, for hold seconds.
void TestHoldBack(float after, float hold);
// Test helper: the right stick is held to the right and the right trigger pulled for that long.
void TestHoldAim(float hold, bool second = false);   // second: only the button of SECOND WEAPON, wherever this player has it
// Test helpers: a real key press (scan code), mouse move and left button through Windows, as if from the keyboard and
// mouse on the desk. Only in the keyboard player's window and only while it is in front; false = not sent.
bool TestKey(int scan, bool down);
bool TestMouse(int x, int y);
bool TestClick(bool down);
bool KeyboardPlayer();
// The in-game SPLITSCREEN CO-OP screen is open (the Flash menu ignores the mouse).
bool MenuOpen();
void SetMenuOpen(bool open);
// The pause menu was asked for with a pad. The game's Flash pause menu needs a mouse cursor, so a pad
// gets one of its own (CSplitMenu::OpenPause). Always true for players without the keyboard.
bool PauseByPad();
// This window has no keyboard and mouse.
bool PadPlayer();
// The pause menu's settings, kept per player in PlayerN/pausemenu.cfg: written at every change.
void KeepSettings();
// The players' own names (SplitPlayers.h), kept in PlayerN/name.cfg. Only for the eyes: in the game a player stays "PlayerN".
string ReadName(int profile);
void WriteName(int profile, const string& name);
const string& OwnName();                      // of this window's player, "" = none
void SetOwnName(const string& name);
void SendOwnAgain();                          // name and suit, with the next list
bool NameToSend(bool known);                  // the server does not have it yet; asked for with every list
const char* PlayerName(int number);           // as the others see them: "PLAYER 2" without a name of their own
const char* EntityName(const char* name);     // the same for an entity's name; anything but "PlayerN" stays as it is
void Expect(int number);                      // this player is on the way into the game
// What the server says about everybody in the game, once a second (CCoopRules::SendPlayers).
void SetPlayers(const char* text);
const SplitPlayers::List& Players();
float PlayersAge();                           // seconds since it last did, -1 = never
// Names or symbols of the buttons in all hints (SplitButtons.h), kept per player in PlayerN/buttons.cfg.
void SetButtons(int style);                    // this window's player
int ReadButtons(int profile);                 // for the setup screen: folder PlayerN
void WriteButtons(int profile, int style);
// While the pause menu is open the game sees the pad at rest, and after it until its buttons are up.
void SetPadPaused(bool paused);
bool PadPaused();
// The pad as it really is.
bool ReadPad(unsigned short& buttons, float& lx, float& ly);
bool ReadPad(SplitPads::Raw& pad);
// This player leaves the running game by choice.
void LeaveGame();
// Pause menu commands that would load a save, a mod or another game over the running co-op
// session (Refused), or give this window another size than its place on the screen (Ignored).
enum EMenuCommand { MenuCommand_Allowed, MenuCommand_Ignored, MenuCommand_Refused };
EMenuCommand MenuCommand(const char* command);
// The intro movies are still playing: no menu hint then.
void SetMenuVideo(bool playing);
bool MenuVideo();
bool NoVideos();                               // the menu comes back after a game
bool SkipsVideo(const SInputEvent& event);     // a key, a mouse button or a pad button went down
// This window has loaded and waits for the others before the game starts.
void SetLobbyWaiting(bool waiting);
bool LobbyWaiting();
// When the wait ended (async seconds), or 0.
float LobbyEnded();
// The downed panel, drawn by the split menu (the Flash panel needs a file built from the game's paks).
struct DownedPanel { bool shown = false; int seconds = 0; int percent = 0; };
DownedPanel& Downed();
// Outside the mission (ForbiddenArea.lua): seconds until it hurts, 0 = it does; older than 3 s no longer counts.
struct EdgePanel { int seconds = -1; float at = 0; };
EdgePanel& Edge();
}
