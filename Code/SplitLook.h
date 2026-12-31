#pragma once

// The suit each player wears: the American or the Korean nanosuit. A player's choice is kept in PlayerN/suit.cfg, goes
// to the server together with the name and comes back to all windows in the list of players (SplitPlayers.h). Every
// window then changes the model by itself; the server keeps its own, which has the same bones.
namespace SplitLook
{
enum ESuit { Suit_American, Suit_Korean, Suit_Count };
inline const char* Name(int suit) { return suit == Suit_Korean ? "KOREAN" : "AMERICAN"; }

int Own();                       // of this window's player
void SetOwn(int suit);           // from the pause menu; saved
void Load();
// Windows only, every frame: a player who does not wear what the list says changes, as soon as that is harmless.
void Update();
}
