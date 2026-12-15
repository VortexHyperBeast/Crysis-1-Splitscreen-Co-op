#pragma once

// Co-op texts in the game's language (English when the game runs in another).
// Texts are UTF-8. Keys are the names in CoopText.cpp, without a prefix.
namespace CoopText
{
// The key itself when there is no such text.
const char* Get(const char* key);
// Get with "{0}" and "{1}" replaced.
string Format(const char* key, const char* first, const char* second = "");
// Text sent across the network names a key as "@coop_<key>" so each client
// shows it in its own language; anything else is returned unchanged.
const char* Localize(const char* text);
// Every key and text as key\x1Ftext\x1E..., for the Flash menus.
const string& Packed();
}
