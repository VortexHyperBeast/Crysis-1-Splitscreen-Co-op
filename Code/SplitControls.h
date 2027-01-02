#pragma once

#include "SplitControlsPage.h"

// The player's own controls in the running game: SplitPads.h says what each action sits on, this file puts it between
// the pad and the game, raises the actions the game's pad does not have, and keeps it all in PlayerN/controls.cfg.
// It belongs to the player's place, like look speed and names: a pad has no name by which it could be known again.
namespace SplitControls
{
// This window's player. Changes count at once.
SplitPads::Controls& Own();
void Load(SplitPads::Controls& controls, int profile);
bool Save(const SplitPads::Controls& controls, int profile);

void Init();                               // reads the player's file
void Update();                             // every frame
void MapPad(SplitPads::Raw& pad);          // the player's pad in, the game's pad out
void RestPad();                            // the game sees no buttons now (pause menu, another pad)

// The game's pad as it was handed over: which button of it is down (XINPUT_GAMEPAD_* mask).
bool GamePadDown(unsigned short mask);
bool FireDown();                           // the button that this player fires with, also in the game's menus

// For the patched CPlayerInput.
bool Raising();                            // the action comes from this file, not from the game's action maps
bool SprintHold();
bool PronesOnCrouch();                     // holding the crouch button lies down
bool ReloadsAlone();                       // RELOAD ONLY has a button: USE / RELOAD does not reload then
void ScaleLook(float& pitch, float& yaw);
float VehicleStick(const char* action, float value);

// What a hint of the game shows for an action: "HOLD B", or "" when the game's own text is right.
// key: the game's name of the key, pad: this player has no keyboard.
const char* HintWord(const char* action, const char* key, bool pad);
const char* FireWord();
const char* VehicleWord(int function);     // F_VFire ...: the button that this player has it on

unsigned Vibration();                      // percent
void UpdateRumble();                       // ends the short try, in the main menu too
void Rumble(int pad, int percent);         // a short try

// Between the page and the game. profile 0: this window's player in the running game, else the setup screen.
// The keyboard key of an action, and what the game does with a key: its name, "" = something without one here, nullptr = free.
bool ActionKey(const char* map, const char* action, char* key, size_t size);
const char* KeyUser(const char* key);

struct Host : SplitControlsPage::Host
{
    int profile = 0, pad = -1;
    bool game = false, touched = false;    // touched: look speed or invert were changed
    SplitPads::Controls* controls = nullptr;

    int Look() override;
    void SetLook(int value) override;
    bool Invert() override;
    void SetInvert(bool on) override;
    bool AimHold() override;
    void SetNames(int style) override;
    void Rumble() override;
    void Changed() override;
    int Keys() override;
    const char* KeyLabel(int row) override;
    const char* KeyText(int row) override;
    int KeyOwner(int row, const char* key) override;
    void BindKey(int row, const char* key, bool swap) override;
    void ResetKeys() override;
};
}
