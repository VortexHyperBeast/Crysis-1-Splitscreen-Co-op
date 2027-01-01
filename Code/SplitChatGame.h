#pragma once

#include "SplitChat.h"

// The text chat inside the game (SplitChat.h has its rules and pictures): the key that opens it, the typing, who gets the
// keyboard when, sending and receiving, the player's settings.
struct SInputEvent;

namespace SplitChat
{
// Turns key presses into letters by the keyboard layout of this PC, whatever it is.
struct Typist
{
    enum Result { Nothing, Send, Cancel };
    Line line;
    void Begin();                                  // an empty line; SHIFT and the like as they are now
    void Modifiers();                              // SHIFT and the like as they are now, nothing held
    Result OnKey(const SInputEvent& event);
    void Repeat();                                 // every frame: a key that stays down

private:
    bool m_shift[2] = {}, m_control[2] = {}, m_alt[2] = {};
    unsigned m_dead = 0;                           // an accent that waits for its letter
    int m_held = -1;                               // the key that stays down
    float m_repeatAt = 0;
    bool Press(int key);
    void Put(unsigned letter);
};

// ---- In a running game
bool OnKey(const SInputEvent& event);              // the keyboard player's window: true = taken
void Update();                                     // every frame, also without rules or a level
void TestMenu();                                   // -split_test, main menu: keys from chat.txt
void Close(const char* why);                       // at once; the keys are the game's again. What was typed is there again for a while
void KeepConsoleShut(bool on);                     // while somebody types: the console's key is a letter like the others
bool Typing();                                     // the keyboard and mouse are the chat's
void Receive(const char* number, const char* coded);   // from the server; number "0" = only close the line
void DrawInGame(SplitArt::Canvas& canvas);
void DrawWaiting(SplitArt::Canvas& canvas);        // on the screen WAITING FOR THE HOST

// ---- Settings
void LoadSettings(Settings& settings, int profile);
Settings& Own();                                   // of this window's player
Host& PageHost();
bool IsKey(const Settings& settings, const char* key);
const char* KeyText(const Settings& settings);     // as it stands on this keyboard
// For the page CONTROLS: a key that is taken there is none for the chat any more.
const char* Key();
void GiveKey(const char* key);                     // "" = the standard one, "none"
}
