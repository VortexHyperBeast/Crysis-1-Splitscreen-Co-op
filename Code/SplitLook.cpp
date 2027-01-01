#include "StdAfx.h"
#include "SplitLook.h"
#include "SplitScreen.h"
#include "SplitPlayers.h"
#include "Game.h"
#include "Actor.h"
#include "Item.h"
#include "NanoSuit.h"
#include "Player.h"
#include <IAnimatedCharacter.h>
#include <ICryAnimation.h>
#include <ICryPak.h>
#include <IScriptSystem.h>
#include <ScriptHelpers.h>
#include <map>
#include <set>
#include <vector>

namespace
{
int g_own = SplitLook::Suit_American;
std::map<EntityId, int> g_failed;     // the suit this player could not be given: not tried again

// The model files stand in the player's Lua Properties (body, first-person body, arms). Both suits have the same set of
// files under the same names, "us" against "asian", so the names are taken from there and not written down here.
string Swap(const char* file, bool korean)
{
    string name = file;
    name.MakeLower();
    name.replace('\\', '/');
    if (name.find("nanosuit") == string::npos) return "";
    const char* const pairs[][2] = { { "/us/", "/asian/" }, { "_us_", "_asian_" }, { "_us.", "_asian." } };
    const string before = name;
    for (const auto& pair : pairs) name.replace(pair[korean ? 0 : 1], pair[korean ? 1 : 0]);
    return name == before ? string() : name;
}

struct SFile { string key, from, to; };

// The bodies of the squad as the campaign has them, for the key under which the body that others see stands.
const char* const kBodyKey = "fileModel";
// Not the ..._helmet.cdf files: all three are the same helmeted soldier, nobody could tell them apart.
const char* Body(int suit)
{
    switch (suit)
    {
    case SplitLook::Suit_Prophet: return "objects/characters/human/story/laurence_barnes/laurence_barnes.cdf";
    case SplitLook::Suit_Psycho: return "objects/characters/human/story/michael_sykes/michael_sykes.cdf";
    case SplitLook::Suit_Jester: return "objects/characters/human/story/martin_hawker/martin_hawker.cdf";
    case SplitLook::Suit_Aztec: return "objects/characters/human/story/harry_cortez/harry_cortez.cdf";
    }
    return nullptr;
}

// What this file becomes for that suit, or nothing if it stays.
string Target(const char* key, const char* file, int suit)
{
    static string s_plain = "objects/characters/human/us/nanosuit/nanosuit_us_multiplayer.cdf";   // the body before one of the squad's
    const bool korean = suit == SplitLook::Suit_Korean;
    if (stricmp(key, kBodyKey)) return Swap(file, korean);
    string now = file;
    now.MakeLower();
    now.replace('\\', '/');
    const bool story = now.find("/story/") != string::npos;
    if (!story) s_plain = now;
    const string plain = story ? s_plain : now, other = Swap(plain.c_str(), korean);
    const string to = Body(suit) ? string(Body(suit)) : other.empty() ? plain : other;
    return to == now ? string() : to;
}

bool Files(IScriptTable* properties, int suit, std::vector<SFile>& files)
{
    bool missing = false;
    IScriptTable::Iterator it = properties->BeginIteration();
    while (properties->MoveNext(it))
    {
        const char* value = nullptr;
        if (!it.sKey || it.value.type != ANY_TSTRING || !it.value.CopyTo(value) || !value) continue;
        const string to = Target(it.sKey, value, suit);
        if (to.empty()) continue;
        const bool there = gEnv->pCryPak->IsFileExist(to.c_str());
        // The splinters of a frozen body (.cgf) may stay the old ones; body and arms may not.
        const bool needed = strstr(to.c_str(), ".cgf") == nullptr;
        if (there || needed) files.push_back({ it.sKey, value, to });
        if (there) continue;
        // Once: this looks twice a second, and what may be missing stays missing.
        static std::set<string> s_told;
        if (s_told.insert(to).second) CryLogAlways("[SplitScreen] Suit: no file %s for %s", to.c_str(), it.sKey);
        missing = missing || needed;
    }
    properties->EndIteration(it);
    return !missing;
}

// The bones are found again by name after a new model; their numbers are the actor's own business.
struct SBones : public CActor
{
    static void Forget(CActor* actor) { memset(actor->*(&SBones::m_boneIDs), -1, sizeof(actor->*(&SBones::m_boneIDs))); }
};

const char* Model(IEntity* entity)
{
    ICharacterInstance* character = entity->GetCharacter(0);
    return character && character->GetICharacterModel() ? character->GetICharacterModel()->GetModelFilePath() : "";
}

// What hangs on the body: "helmet:nanosuit_helm_neck_sykes.chr ...". The squad's bodies stand on the same skeleton file, so these tell them apart.
string Parts(IEntity* entity)
{
    string parts;
    ICharacterInstance* character = entity->GetCharacter(0);
    IAttachmentManager* manager = character ? character->GetIAttachmentManager() : nullptr;
    for (int i = 0; manager && i < manager->GetAttachmentCount(); ++i)
    {
        IAttachment* part = manager->GetInterfaceByIndex(i);
        IAttachmentObject* object = part ? part->GetIAttachmentObject() : nullptr;
        if (!object) continue;
        const char* file = "";
        if (ICharacterInstance* skin = object->GetICharacterInstance()) file = skin->GetFilePath();
        else if (IStatObj* piece = object->GetIStatObj()) file = piece->GetFilePath();
        if (!file || !*file) continue;
        parts += string(" ") + part->GetName() + ":" + file;
    }
    parts.MakeLower();
    return parts;
}

// Not in the middle of something that holds on to the old model.
bool Busy(CPlayer* player)
{
    const auto* stats = static_cast<const SPlayerStats*>(player->GetActorStats());
    CNanoSuit* suit = player->GetNanoSuit();
    return player->GetHealth() <= 0 || player->GetLinkedVehicle() || player->GetEntity()->IsHidden() || player->IsFrozen() ||
        !player->GetEntity()->GetPhysics() || !stats || stats->isRagDoll || stats->isOnLadder.Value() || stats->isGrabbed ||
        (suit && (suit->GetMode() == NANOMODE_CLOAK || suit->GetCloak()->IsActive())) || SplitScreen::CinemaOn();
}

void Wear(CPlayer* player, int suit)
{
    IEntity* entity = player->GetEntity();
    IScriptTable* script = entity->GetScriptTable();
    SmartScriptTable properties;
    if (!script || !script->GetValue("Properties", properties)) return;
    std::vector<SFile> files;
    const bool complete = Files(properties, suit, files);
    if (files.empty()) return;   // wears it already
    if (!complete) { g_failed[entity->GetId()] = suit; return; }
    if (Busy(player)) return;

    // A table of their own: the class may share one between all players.
    SmartScriptTable own(gEnv->pScriptSystem);
    own->Clone(properties, true);
    for (const SFile& file : files) own->SetValue(file.key.c_str(), file.to.c_str());
    script->SetValue("Properties", own);

    // What hangs on the old model is taken off before and put on afterwards, like changing weapons.
    auto* item = static_cast<CItem*>(player->GetCurrentItem());
    const bool held = item && item->IsSelected() && !item->IsMounted();
    if (held) item->Select(false);
    Script::CallMethod(script, "SetActorModel", player->IsClient());
    SBones::Forget(player);
    player->InitActorAttachments();
    player->Physicalize();
    if (player->GetAnimatedCharacter()) player->GetAnimatedCharacter()->ResetState();
    if (CNanoSuit* nano = player->GetNanoSuit()) nano->SelectSuitMaterial();
    if (held) item->Select(true);

    const string model = Model(entity);
    const bool squad = Body(suit) && !player->IsClient();
    const string parts = Parts(entity);
    const bool worn = squad ? (model + parts).find("/story/") != string::npos : strstr(model.c_str(), suit == SplitLook::Suit_Korean ? "/asian/" : "/us/") != nullptr;
    if (!worn) g_failed[entity->GetId()] = suit;
    CryLogAlways("[SplitScreen] Suit of %s: %s %s (%s, %d files, item %s)", entity->GetName(), SplitLook::Name(suit),
        worn ? "on" : "FAILED", model.c_str(), int(files.size()), held ? item->GetEntity()->GetClass()->GetName() : "none");
    for (const SFile& file : files) CryLogAlways("[SplitScreen]   %s: %s", file.key.c_str(), file.to.c_str());
    if (squad) CryLogAlways("[SplitScreen]   parts:%s", parts.c_str());
}

string File()
{
    const string folder = SplitScreen::DataFolder();
    if (folder.empty() || SplitScreen::Profile() < 1) return "";
    string path;
    path.Format("%s\\Player%d\\suit.cfg", folder.c_str(), SplitScreen::Profile());
    return path;
}
}

int SplitLook::Own() { return g_own; }

int SplitLook::Named(const char* name)
{
    for (int suit = 0; suit < Suit_Count; ++suit) if (!stricmp(name, Name(suit))) return suit;
    return Suit_American;
}

void SplitLook::Load()
{
    const string path = File();
    FILE* file = path.empty() ? nullptr : fopen(path.c_str(), "r");
    if (!file) return;
    char word[32] = {};
    if (fscanf(file, "suit %31s", word) == 1 ) g_own = Named(word) < kOffered ? Named(word) : Suit_American;
    fclose(file);
}

void SplitLook::SetOwn(int suit)
{
    g_own = suit > 0 && suit < kOffered ? suit : Suit_American;
    SplitScreen::SendOwnAgain();
    CryLogAlways("[SplitScreen] Own suit: %s", Name(g_own));
    const string path = File();
    if (path.empty()) return;
    string text;
    text.Format("suit %s\n", Name(g_own));
    text.MakeLower();
    SplitScreen::SaveText(path, text);
}

void SplitLook::Update()
{
    if (!gEnv->bClient || gEnv->bServer || SplitScreen::PlayersAge() < 0) return;
    static float s_next = 0;
    const float now = SplitScreen::Seconds();
    if (now < s_next && s_next - now <= 1) return;
    s_next = now + 0.5f;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        const char* name = actor->GetEntity()->GetName();
        if (!actor->IsPlayer() || strnicmp(name, "Player", 6) || name[6] < '1' || name[6] > '4' || name[7]) continue;
        const SplitPlayers::Entry& entry = SplitScreen::Players().players[name[6] - '1'];
        if (!entry.in || !entry.known) continue;
        auto failed = g_failed.find(actor->GetEntityId());
        if (failed != g_failed.end())
        {
            if (failed->second == entry.suit) continue;
            g_failed.erase(failed);
        }
        Wear(static_cast<CPlayer*>(actor), entry.suit);
    }
}
