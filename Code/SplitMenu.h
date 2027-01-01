#pragma once

#include <IGameFramework.h>
#include <IInput.h>
#include <IHardwareMouse.h>
#include "SplitArt.h"
#include "SplitChatGame.h"
#include "SplitControls.h"
#include "SplitOnline.h"
#include "SplitPlayers.h"
#include <vector>

// In-game split-screen setup ("SPLITSCREEN CO-OP" screen), like the Far Cry
// and Area 51 co-op mods: opens from the main menu with its button on the right, F2 or
// BACK + START on any pad. Pads join by pressing A or START (X leaves), a monitor preview shows the
// split, and START opens one window per player through the split-screen
// launcher. Everything is drawn with the renderer and the game font, so no
// Flash menu (Crytek file) has to be shipped.
class CSplitMenu : public IGameFrameworkListener, public IInputEventListener
{
public:
    void Init(IGameFramework* framework);
    void Shutdown();
    // Called every frame from the game update.
    void Update();
    // In-game overlays (waiting, downed, respawn), drawn from the game rules update.
    void DrawInGame();
    // The pause menu for pads, drawn over their running game (the others play on).
    void OpenPause();
    void ClosePause();
    bool IsPaused() const { return m_paused; }
    // The SPLITSCREEN CO-OP button drawn over the game's own menus: true = the mouse is on it, not for them.
    bool ButtonMouse(int x, int y, EHARDWAREMOUSEEVENT event);
    void WindowsClick(EHARDWAREMOUSEEVENT event);
    // D-pad, arrow keys and A for the same button: true = used up, the menu does nothing with it.
    bool ButtonKey(const SInputEvent& event);
    // The end credits, full screen. Returns true once they have rolled through.
    bool DrawCredits(float since) const;
    // One line in the middle, as high at every resolution (y and size of 600), never wider than the window.
    void DrawMiddle(float y, const char* text, float size) const;
    void DrawLeft(float y, const char* text, float size) const;
    bool IsOpen() const { return m_open; }

    // IGameFrameworkListener
    void OnPostUpdate(float deltaTime) override;
    void OnSaveGame(ISaveGame*) override {}
    void OnLoadGame(ILoadGame*) override {}
    void OnLevelEnd(const char*) override {}
    void OnActionEvent(const SActionEvent&) override {}

    // IInputEventListener
    bool OnInputEvent(const SInputEvent& event) override;

    enum { MaxPlayers = 4 };
    // ONLINE CO-OP uses the same setup page for the players of this PC, between two pages of its own (SplitOnline.h).
    enum EPage { Page_Setup, Page_Choice, Page_Code, Page_Notice, Page_Lobby };
    enum ERow { Row_Players, Row_Layout, Row_Keyboard, Row_Chapter, Row_Difficulty, Row_Subtitles, Row_Sound, Row_Buttons, Row_Light, Row_Tags, Row_Start, Row_Controls, Row_Cancel, Row_Count };

private:
    void DrawTeammates(IActor* local) const;
    void DrawOverlays();
    void UpdatePause();
    void ChangePause(int direction, bool wrap);
    void DrawPause();
    // The page SPLITSCREEN CO-OP of the pause menu: pads are moved between the views.
    void OpenTeam(bool mouse);
    void CloseTeam();
    void UpdateTeam();
    void TeamKey(const SInputEvent& event);
    void PauseKey(const SInputEvent& event);
    bool KeyboardWindow() const;
    void DropPad(int slot);
    void SwitchLayout();
    void TeamMessage(const char* text, bool problem, float seconds = 4);
    void FillTeamView();
    void SetMouse(bool on);
    void UpdateInGame();
    bool ButtonShown() const;
    bool DraggedPad(float& x, float& y) const;
    int SetupPadAt(float x, float y) const;
    void HoldVehicle(bool hold);   // the vehicle this player drives stands still while the pause menu is open
    struct SPad
    {
        bool connected = false;
        unsigned short buttons = 0, previous = 0;
        float lx = 0, ly = 0;
        float rx = 0, ry = 0;
        unsigned short nav = 0;        // directions to move this frame (with key repeat)
        unsigned short heldDirection = 0;
        float repeatAt = 0;
        bool waitRest = false;         // moves nothing until it was at rest for a moment
        float restFrom = 0;
        int lastLogged = -1;
        SplitPads::Raw raw;            // setup screen: the whole pad
        unsigned short taps = 0;       // pressed and let go since the last frame
        // On or off, the buttons, and the stick in the middle or not.
        int nowLogged() const { return (connected ? 1 : 0) | (lx * lx + ly * ly > 0.36f ? 2 : 0) | (int(buttons) << 2); }
        bool Pressed(unsigned short mask) const { return (buttons & mask) && !(previous & mask); }
    };

    static void ReadDirections(SPad& pad);
    void Open();
    // Online co-op
    void OpenOnline(int pad);
    void SetOnline(bool online);
    void SetOnlineSplit(bool split);
    void Choose(int choice, int pad);
    void PressKey(int key);
    void TypeLetter(int letter);
    void ShowTypingMessage(const char* text);
    string& Typed() { return m_atAddress ? m_address : m_code; }
    void PasteCode();
    void OnlineInput(int up, int side, bool accept, bool back, int pad);
    void Back();                         // one page back, or closed
    int MostPlayers() const { return !m_online ? int(MaxPlayers) : m_onlineSplit ? MaxPlayers - 1 : 1; }
    int ButtonAt(float x, float y) const;
    void DrawGathering();
    // The lobby: the launcher runs already and holds the connections; this page shows its lobby.cfg and answers in lobby-ask.txt.
    void OpenLobby(void* launcher);
    void LeaveLobby();
    void UpdateLobby();
    void AskLobby(bool begin, bool leave);
    void LobbyInput(int up, int side, bool accept, bool back);
    void DrawLobby();
    void ReadSave();                     // chapter reached, date and players of the chosen save
    SplitOnline::Lobby m_lobby;
    void* m_launcher = nullptr;
    int m_lobbyRow = SplitOnline::Lobby_Start, m_save = 1;
    bool m_lobbySure = false, m_lobbyAsked = false;   // the host wants to close it; START was pressed
    float m_lobbyRead = 0, m_lobbyOpened = 0;
    string m_saveNote;
    bool m_launcherFirst = false;        // the menu came back into a lobby that was there already
    bool m_lobbyShown = false, m_leaving = false;
    bool ReadNotice();                   // why the last online game ended, from the launcher
    string m_notice;
    bool m_noticeRead = false;
    int ReadCodes();
    bool m_online = false;               // the open screen is ONLINE CO-OP
    bool m_onlineSplit = true;           // SPLITSCREEN CO-OP: YES
    bool m_joinGame = false;             // JOIN, not HOST
    EPage m_page = Page_Setup;
    int m_choice = 1, m_key = 0;         // selected on the pages Choice and Code
    string m_code;
    string m_address;                    // the host's, typed by hand; "" = the search is enough
    bool m_offerAddress = false, m_atAddress = false;   // after a search that found nothing; it is being typed
    int m_splitPlayers = 2, m_splitKeyboard = 0, m_splitPads[4] = {0, 1, -1, -1};   // the setup of YES while NO is chosen
    int m_splitChapter = 0;              // the split-screen setup's own, while the online one is open
    bool m_askOnline = false;            // which of the two buttons was pressed
    string m_hostCode, m_networks[3];     // of the host's game, for the waiting screen and the pause menu
    float m_codesRead = -10;
    unsigned short m_gatherButtons = 0xFFFF;
    bool m_gathering = false;            // the press watcher runs for this page
    float m_gatherAsked = 0;             // until when a second hold of B ends the game for everybody
    float m_gatherLeave = -1;            // since when B is held there; 0 = it has left
    void Close();
    void ShowFlashMenu(bool show);
    bool OnMainMenu() const;
    void PollPads();
    void Navigate(int up, int side, bool accept, bool back);
    void Change(int row, int direction);
    void Activate(int row);
    void JoinPad(int pad);
    void LeavePad(int pad);
    void Start();
    void Load();
    void Save() const;
    void Draw();
    float m_deadSince = 0;
    // The list of the players, and the page on which somebody types their name: in the pause menu and on the setup screen.
    void DrawPlayers(float x, float y, float w, int columns);
    int NameAt(float x, float y) const;            // setup screen: whose name is there, 0-3 or -1
    void NameRect(int player, float& x, float& y, float& w, float& h) const;
    string SetupName(int player) const;
    void OpenName(int number, const string& name, int pad);
    void CloseName(bool keep);
    void PressName(int key);
    void NamePad(const SPad& pad);
    void NameKey(const SInputEvent& event);
    SplitArt::Area NameBox() const;
    void DrawName();
    SplitPlayers::Typing m_name;
    int m_namePad = -1;                            // setup screen: the pad that types
    string m_names[4];                             // setup screen: the players' own names
    // The page CONTROLS (SplitControlsPage.h): over a player's own view, or on the setup screen for each player in turn.
    void OpenControls(int player, int pad);
    void ShowControls(int player);                 // setup screen: another player's
    void UpdateControls(const SplitPads::Raw& raw, bool connected, unsigned short taps);
    void ControlsKey(const SInputEvent& event);
    void EndControls();
    void DrawControls();
    SplitControlsPage::Page m_controls;
    SplitControlsPage::Input m_controlsInput;      // from the keyboard and mouse, until the next frame
    string m_controlsKey;
    SplitControls::Host m_controlsHost;
    SplitPads::Controls m_controlsEdit;            // setup screen: of the player who is shown
    int m_controlsPad = -1;                        // setup screen: the pad that moves the page
    int m_activePad = -1;                          // setup screen: the pad whose press is being handled, -1 = keyboard or mouse
    // The page CHAT of the pause menu (SplitChat.h), and the chat of the lobby.
    void OpenChat();
    void UpdateChat(const SPad& pad);
    void ChatKey(const SInputEvent& event);
    SplitChat::Page m_chat;
    SplitChat::Input m_chatInput;                  // from the keyboard and mouse, until the next frame
    string m_chatKey;
    bool LobbyChatKey(const SInputEvent& event);   // true = taken
    void UpdateLobbyChat();
    void DrawLobbyChat();
    SplitChat::Settings m_lobbyChat;               // of the player with the keyboard
    SplitChat::Log m_lobbyLog;
    SplitChat::Typist m_lobbyTypist;
    SplitChat::Limit m_lobbyLimit;
    bool m_lobbyTyping = false;
    int m_lobbyTypingKey = -1;                     // the key that opened it, until it was let go
    unsigned m_lobbyLast = 0;                      // the newest message that was read
    int m_lobbySent = 0;                           // messages from here
    std::vector<string> m_lobbySaid;               // the last of them, for the launcher
    float m_lobbyNote = 0;
    enum EPauseRow { Pause_Resume, Pause_Team, Pause_Name, Pause_Suit, Pause_Controls, Pause_LookSpeed, Pause_Invert, Pause_Buttons, Pause_Tags, Pause_Chat, Pause_Leave, Pause_Count };
    // CHAT is there in online games only. Rows are counted as they are seen; the last one is always LEAVE GAME.
    static int PauseRows();
    static int PauseRowAt(int seen);               // which row stands there
    static int PauseSeen(int row);                 // where that row stands
    bool m_paused = false;
    bool m_leaveAsked = false;   // LEAVE GAME was chosen: asks once more
    int m_pauseRow = Pause_Resume;
    bool m_pauseChanged = false;
    bool m_pauseStickHeld = false;   // held since before the menu opened: does not move the selection
    unsigned short m_pauseStick = 0; // the direction the stick is pushed in, until it is back in the middle
    float m_pauseStickRest = -1;     // since when the stick is in the middle
    SPad m_pausePad;
    EntityId m_heldVehicle = 0;
    bool m_inGame = false;       // this is the keyboard player's window of a running game, not the main menu
    bool m_team = false;         // the page is open
    bool m_teamAsked = false;    // open the screen (in the game: the pause menu) once the game's own menu is gone
    float m_openedAt = 0;
    float m_closedAt = -10;
    bool PadOpensScreen(const SInputEvent& event) const;
    int m_navLogs = 0;
    void LogScreen(const char* when);
    float m_mouseFrom = 0;       // clicks count from then on, see StrayClick
    bool StrayClick(const SInputEvent& event) const;
    unsigned short m_pauseKeys = 0;   // pressed on the keyboard or mouse since the last frame, as pad buttons
    bool m_mouseShown = false;
    int m_pausePadIndex = -1;    // which pad m_pausePad is
    int m_teamPad = -1;          // this window's pad when the page opened
    int m_teamSeq = 0;           // the team when something was asked for
    float m_teamAskedAt = -1;    // since when the launcher's answer is awaited
    string m_teamText;
    bool m_teamProblem = false;
    float m_teamTextUntil = 0;
    SplitArt::TeamView m_view;
    bool m_buttonShown = false;
    bool m_buttonPressed = false;
    bool m_buttonFocused = false;   // chosen with the D-pad or the arrow keys
    float m_buttonFocusedAt = 0;
    int m_buttonPad = -1;        // the pad that pressed it
    int m_button = 0;            // which one is pressed or chosen: 0 SPLITSCREEN CO-OP, 1 ONLINE CO-OP
    float m_buttonHover = 0, m_onlineHover = 0;
    int m_dragPad = -1;          // setup screen: the pad the mouse is moving
    // Setup screen: every pad has a pointer of its own, moved with the right stick; RT or RB is its mouse button.
    struct SPointer { bool shown = false; float x = 400, y = 300, usedAt = 0; int drag = -1; } m_pointers[MaxPlayers];
    float m_pointersAt = 0;
    bool UpdatePointer(int pad, int player, float time);
    void DropSetupPad(int pad, float x, float y);
    void ClickRow(float x, float y, bool back);
    string RowText(int row) const;
    string PauseText(int row) const;
    bool Dragged(int pad) const;
    void DrawRect(float x, float y, float w, float h, float r, float g, float b, float a) const;
    void DrawLabel(float x, float y, const char* text, float size, float r, float g, float b, float a, bool center = false) const;
    void DrawLatin(float x, float y, const char* text, float size, float sx, float r, float g, float b, float a) const;   // one byte a letter, ISO 8859-1
    void DrawLabelWide(float x, float y, const char* text, float size, float sx, float r, float g, float b, float a, bool center) const;
    friend struct SMenuCanvas;
    void RowRect(int row, float& x, float& y, float& w, float& h) const;
    void PlayerRect(int player, float& x, float& y, float& w, float& h) const;
    int RowAt(float x, float y) const;
    bool MousePosition(float& x, float& y) const;

    IGameFramework* m_framework = nullptr;
    bool m_open = false;
    bool m_listening = false;
    IInputEventListener* m_previousExclusive = nullptr;
    int m_row = Row_Start;
    string m_message;
    float m_startedAt = -1;      // the launcher runs; this window stays until its dark screen is up
    void* m_screenReady = nullptr;
    float m_messageUntil = 0;
    SPad m_pads[MaxPlayers];

    // Saved settings
    int m_players = 2;
    int m_layout = 0;           // 0 top/bottom, 1 side by side, 2 one per monitor
    bool HasInput(int player) const;     // a pad that is on, or the keyboard
    int Joined() const;                  // players who have one
    int m_padOf[MaxPlayers] = {-1, -1, -1, -1};
    int m_keyboardPlayer = 1;   // 0 = nobody
    int m_chapter = 0;
    // -split_test: clicks and drags with the real mouse, read from a file ("click button", "drag pad2 player1").
    void UpdateTestMouse();
    bool TestPoint(const char* name, float& x, float& y) const;
    struct STestMouse { bool drag = false; int step = -1, scan = 0; unsigned long flags = 0; float x = 0, y = 0, toX = 0, toY = 0, next = 0; bool front = false; string text; bool fed = false; int fedKey = 0; float atX = 0, atY = 0; } m_testMouse;
    float m_windowsClickAt = -1, m_inputClickAt = -1;   // the last left click by Windows' messages and by the input system
    void LogState(bool mainMenu);   // -split_test: the screen in words, for test scripts
    string m_loggedState;
    int m_reached = -1;   // chapter the last session reached (progress.cfg), or -1
    void LoadProgress();
    int m_difficulty = 2;       // 1-4
    bool m_soundPlayer1Only = false;
    int m_light = 0;            // shadows when four play on this PC: 0 = as chosen in the graphics menu, 2 = medium, 1 = low
    bool m_tags = false;        // teammate tags and edge markers (off by default)
    int m_buttons = 0;          // names of the buttons (SplitButtons::Style), 2 = the players have different ones
    int m_ownButtons[MaxPlayers] = {};
    bool m_buttonsMixed = false;
    void ReadButtons();
    void ChangeButtons(int direction);
    int m_subtitles = 1;        // 0 off, 1 all, 2 cutscenes only
};
