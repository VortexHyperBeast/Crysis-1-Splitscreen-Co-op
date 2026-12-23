#pragma once

#include <IGameFramework.h>
#include <IInput.h>

// In-game split-screen setup ("SPLITSCREEN CO-OP" screen), like the Far Cry
// and Area 51 co-op mods: opens from the main menu with F2 or BACK + START on
// any pad. Pads join by pressing A (X leaves), a monitor preview shows the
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
    // The end credits, full screen. Returns true once they have rolled through.
    bool DrawCredits(float since) const;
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
    enum ERow { Row_Players, Row_Layout, Row_Keyboard, Row_Chapter, Row_Difficulty, Row_Subtitles, Row_Sound, Row_Tags, Row_Start, Row_Cancel, Row_Count };

private:
    void DrawTeammates(IActor* local) const;
    void DrawOverlays();
    void UpdatePause();
    void ChangePause(int direction, bool wrap);
    void DrawPause() const;
    void HoldVehicle(bool hold);   // the vehicle this player drives stands still while the pause menu is open
    struct SPad
    {
        bool connected = false;
        unsigned short buttons = 0, previous = 0;
        float lx = 0, ly = 0;
        unsigned short nav = 0;        // directions to move this frame (with key repeat)
        unsigned short heldDirection = 0;
        float repeatAt = 0;
        bool Pressed(unsigned short mask) const { return (buttons & mask) && !(previous & mask); }
    };

    static void ReadDirections(SPad& pad);
    void Open();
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
    enum EPauseRow { Pause_Resume, Pause_LookSpeed, Pause_Invert, Pause_Tags, Pause_Leave, Pause_Count };
    bool m_paused = false;
    bool m_leaveAsked = false;   // LEAVE GAME was chosen: asks once more
    int m_pauseRow = Pause_Resume;
    bool m_pauseChanged = false;
    bool m_pauseStickHeld = false;   // held since before the menu opened: does not move the selection
    unsigned short m_pauseStick = 0; // the direction the stick is pushed in, until it is back in the middle
    float m_pauseStickRest = -1;     // since when the stick is in the middle
    SPad m_pausePad;
    EntityId m_heldVehicle = 0;
    void DrawRect(float x, float y, float w, float h, float r, float g, float b, float a) const;
    void DrawLabel(float x, float y, const char* text, float size, float r, float g, float b, float a, bool center = false) const;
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
    int m_padOf[MaxPlayers] = {-1, -1, -1, -1};
    int m_keyboardPlayer = 1;   // 0 = nobody
    int m_chapter = 0;
    void LogState(bool mainMenu);   // -split_test: the screen in words, for test scripts
    string m_loggedState;
    float m_padWarnUntil = -1;   // START was pressed with a player's pad off
    int m_reached = -1;   // chapter the last session reached (progress.cfg), or -1
    void LoadProgress();
    int m_difficulty = 2;       // 1-4
    bool m_soundPlayer1Only = false;
    bool m_tags = false;        // teammate tags and edge markers (off by default)
    int m_subtitles = 1;        // 0 off, 1 all, 2 cutscenes only
};
