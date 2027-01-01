#pragma once

// The suit each player wears: the American or the Korean nanosuit, or the look of one of the squad. A player's choice is kept in PlayerN/suit.cfg, goes
// to the server together with the name and comes back to all windows in the list of players (SplitPlayers.h). Every
// window then changes the model by itself; the server keeps its own, which has the same bones.
namespace SplitLook
{
// The squad wears the American suit: what differs is the body that the others see. The player's own view stays as it is.
enum ESuit { Suit_American, Suit_Korean, Suit_Prophet, Suit_Psycho, Suit_Jester, Suit_Aztec, Suit_Count };
// The pause menu offers the first so many: a look comes in once it has been seen working in the game.
const int kOffered = Suit_Korean + 1;
inline const char* Name(int suit)
{
    static const char* const names[Suit_Count] = { "AMERICAN", "KOREAN", "PROPHET", "PSYCHO", "JESTER", "AZTEC" };
    return names[suit >= 0 && suit < Suit_Count ? suit : 0];
}
int Named(const char* name);     // American if there is none of that name

int Own();                       // of this window's player
void SetOwn(int suit);           // from the pause menu; saved
void Load();
// Windows only, every frame: a player who does not wear what the list says changes, as soon as that is harmless.
void Update();
}
