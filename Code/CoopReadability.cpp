#include "StdAfx.h"
#include "CoopReadability.h"
#include "CoopMode.h"
#include "CoopRules.h"
#include "Game.h"
#include "Actor.h"
#include "CoopGrunt.h"
#include "CoopAliens.h"
#include <IAgent.h>
#include <IAISystem.h>
#include <IEntityProxy.h>
#include <windows.h>
#include <algorithm>
#include <cstring>
#undef PlaySound

namespace
{
// A squadmate this close answers a group line, as the packs' responses expect.
const float ResponseRange = 25.0f;

// The AI system asks the proxy how long a readability blocks its group before
// it plays it, for the behaviours' signals and the goal pipes' alike.
struct Request { IPuppetProxy* proxy; string signal; };
std::vector<Request> g_requests;
std::map<IPuppetProxy*, EntityId> g_speakers;
using BlockingFn = void (*)(IPuppetProxy*, const char*, float&, int&);
BlockingFn g_blocking = nullptr;
bool g_hookTried = false;

void CatchBlocking(IPuppetProxy* proxy, const char* signal, float& time, int& id)
{
    g_blocking(proxy, signal, time, id);
    if (signal && *signal && g_requests.size() < 256) g_requests.push_back({ proxy, signal });
}

// The slot the compiler calls a method through: its vcall thunk is
// "mov rax,[rcx]; jmp [rax+offset]", behind an incremental-link jump.
template <class Method> int VirtualSlot(Method method)
{
    static_assert(sizeof(method) == sizeof(void*), "single-inheritance member pointer");
    const unsigned char* code = nullptr;
    std::memcpy(&code, &method, sizeof(code));
    if (code[0] == 0xE9) code += 5 + *reinterpret_cast<const int32*>(code + 1);
    if (code[0] != 0x48 || code[1] != 0x8B || code[2] != 0x01 || code[3] != 0xFF) return -1;
    if (code[4] == 0x60) return code[5] / sizeof(void*);
    if (code[4] == 0xA0) return *reinterpret_cast<const int32*>(code + 5) / int(sizeof(void*));
    return -1;
}

IPuppetProxy* PuppetProxy(IEntity* entity)
{
    IAIObject* ai = entity ? entity->GetAI() : nullptr;
    IUnknownProxy* proxy = ai ? ai->GetProxy() : nullptr;
    IPuppetProxy* puppet = nullptr;
    return proxy && proxy->QueryProxy(AIPROXY_PUPPET, reinterpret_cast<void**>(&puppet)) ? puppet : nullptr;
}

bool PatchSlot(void** table, int slot, void* hook, void** original, const char* name)
{
    MEMORY_BASIC_INFORMATION memory = {};
    DWORD protection = 0;
    const bool valid = slot > 0 && VirtualQuery(table[slot], &memory, sizeof(memory)) &&
        memory.AllocationBase == GetModuleHandleA("CryAction.dll");
    if (!valid || !VirtualProtect(&table[slot], sizeof(void*), PAGE_READWRITE, &protection))
    {
        CryLogAlways("[CrysisCoop] PROXY hook failed name=%s slot=%d", name, slot);
        return false;
    }
    *original = table[slot];
    table[slot] = hook;
    VirtualProtect(&table[slot], sizeof(void*), protection, &protection);
    CryLogAlways("[CrysisCoop] PROXY hook installed name=%s slot=%d", name, slot);
    return true;
}

// AI:AIAnim and the goal pipes' "animation" goal set the graph's Signal or
// Action input through the proxy and wait for it to report the clip played.
// The headless server has no clips, so its graph never takes the input nor
// reports it, and the actor stands frozen. Here the clients get the animation
// and the AI hears it played after a clip's usual length.
const float SignalSeconds = 2.5f;
struct PlayedAnimation { string value; bool signal; float at; float seconds = SignalSeconds; };
std::map<IUnknownProxy*, std::vector<PlayedAnimation>> g_played;
using SetInputFn = bool (*)(IUnknownProxy*, EAIAGInput, const char*);
using ResetInputFn = bool (*)(IUnknownProxy*, EAIAGInput);
using PlayedFn = bool (*)(IUnknownProxy*, const char*);
SetInputFn g_setInput = nullptr;
ResetInputFn g_resetInput = nullptr;
PlayedFn g_signalPlayed = nullptr;
PlayedFn g_actionStarted = nullptr;

IEntity* Speaker(IPuppetProxy* proxy);

bool CatchSetInput(IUnknownProxy* proxy, EAIAGInput input, const char* value)
{
    const bool set = g_setInput(proxy, input, value);
    if (!value || !*value || !stricmp(value, "none") || !stricmp(value, "idle")) return set;
    IPuppetProxy* puppet = nullptr;
    IEntity* entity = proxy->QueryProxy(AIPROXY_PUPPET, reinterpret_cast<void**>(&puppet)) ? Speaker(puppet) : nullptr;
    IActor* actor = entity ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId()) : nullptr;
    if (!actor) return set;
    const bool signal = input == AIAG_SIGNAL;
    const auto remember = [&](float seconds) {
        auto& played = g_played[proxy];
        played.erase(std::remove_if(played.begin(), played.end(), [&](const PlayedAnimation& old) { return old.signal == signal; }), played.end());
        played.push_back({ value, signal, gEnv->pTimer->GetCurrTime(), seconds });
    };
    if (!IsCoopGrunt(entity))
    {
        // An alien's melee clip: reported played once its clip would end.
        const float seconds = CoopAlienAnimation(entity, value, signal);
        if (seconds <= 0) return set;
        remember(seconds);
        return true;
    }
    remember(SignalSeconds);
    // A graph that took the input is sampled and sent as usual.
    if (!set) static_cast<CCoopGrunt*>(actor)->ReplicateAnimation(value, signal);
    CryLogAlways("[CrysisCoop] NPC proxy animation name=%s value=%s signal=%d graph=%d", entity->GetName(), value, signal ? 1 : 0, set ? 1 : 0);
    return true;
}

bool CatchResetInput(IUnknownProxy* proxy, EAIAGInput input)
{
    auto played = g_played.find(proxy);
    if (played != g_played.end())
        played->second.erase(std::remove_if(played->second.begin(), played->second.end(),
            [&](const PlayedAnimation& old) { return old.signal == (input == AIAG_SIGNAL); }), played->second.end());
    return g_resetInput(proxy, input);
}

const PlayedAnimation* Played(IUnknownProxy* proxy, const char* value, bool signal)
{
    auto played = g_played.find(proxy);
    if (played == g_played.end() || !value) return nullptr;
    for (const PlayedAnimation& animation : played->second)
        if (animation.signal == signal && !stricmp(animation.value.c_str(), value)) return &animation;
    return nullptr;
}

bool CatchSignalPlayed(IUnknownProxy* proxy, const char* value)
{
    if (g_signalPlayed(proxy, value)) return true;
    const PlayedAnimation* played = Played(proxy, value, true);
    return played && gEnv->pTimer->GetCurrTime() - played->at >= played->seconds;
}

bool CatchActionStarted(IUnknownProxy* proxy, const char* value)
{
    return g_actionStarted(proxy, value) || Played(proxy, value, false);
}

// All puppets share CryAction's proxy class and so its table.
void InstallHook(IPuppetProxy* proxy)
{
    g_hookTried = true;
    void** table = *reinterpret_cast<void***>(proxy);
    PatchSlot(table, VirtualSlot(&IPuppetProxy::GetReadabilityBlockingParams), reinterpret_cast<void*>(&CatchBlocking),
        reinterpret_cast<void**>(&g_blocking), "readability");
    PatchSlot(table, VirtualSlot(&IUnknownProxy::SetAGInput), reinterpret_cast<void*>(&CatchSetInput),
        reinterpret_cast<void**>(&g_setInput), "SetAGInput");
    PatchSlot(table, VirtualSlot(&IUnknownProxy::ResetAGInput), reinterpret_cast<void*>(&CatchResetInput),
        reinterpret_cast<void**>(&g_resetInput), "ResetAGInput");
    PatchSlot(table, VirtualSlot(&IUnknownProxy::IsSignalAnimationPlayed), reinterpret_cast<void*>(&CatchSignalPlayed),
        reinterpret_cast<void**>(&g_signalPlayed), "IsSignalAnimationPlayed");
    PatchSlot(table, VirtualSlot(&IUnknownProxy::IsActionAnimationStarted), reinterpret_cast<void*>(&CatchActionStarted),
        reinterpret_cast<void**>(&g_actionStarted), "IsActionAnimationStarted");
}

IEntity* Speaker(IPuppetProxy* proxy)
{
    const auto known = g_speakers.find(proxy);
    if (known != g_speakers.end())
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(known->second);
        if (PuppetProxy(entity) == proxy) return entity;
    }
    // A new proxy, or one freed and made again for another entity.
    g_speakers.clear();
    IEntity* found = nullptr;
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
        if (IPuppetProxy* puppet = PuppetProxy(entity))
        {
            g_speakers[puppet] = entity->GetId();
            if (puppet == proxy) found = entity;
        }
    return found;
}

// Each client's actor scripts ask for their pain and death; the AI they would
// play it through lives on the server, so the call is passed on here.
const char PainScript[] = R"(
if not CoopReadabilityQueue then
  CoopReadabilityQueue = {}
  local play = AI.PlayReadabilitySound
  AI.PlayReadabilitySound = function(id, text, stop)
    if id and text and #CoopReadabilityQueue < 64 then
      table.insert(CoopReadabilityQueue, { id = id, text = text, stop = stop and true or false })
    end
    return play(id, text, stop)
  end
end
)";

IActor* Actor(EntityId id)
{
    return g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id);
}

bool Alive(IEntity* entity)
{
    IActor* actor = entity ? Actor(entity->GetId()) : nullptr;
    return actor && actor->GetHealth() > 0;
}

string Property(IEntity* entity, const char* name)
{
    SmartScriptTable properties;
    const char* value = nullptr;
    IScriptTable* script = entity->GetScriptTable();
    if (script && script->GetValue("Properties", properties) && properties->GetValue(name, value) && value) return value;
    return "";
}

string CellText(XmlNodeRef cell)
{
    for (int i = 0; i < cell->getChildCount(); ++i)
        if (!strcmp(cell->getChild(i)->getTag(), "Data")) return cell->getChild(i)->getContent();
    return "";
}

bool IsEvent(const string& name)
{
    return name.find(':') != string::npos;
}

bool Speaking(ISound* sound)
{
    return sound && (sound->IsLoading() || sound->IsPlaying() || sound->IsPlayingVirtual());
}
}

void CCoopReadability::Params::SerializeWith(TSerialize ser)
{
    ser.Value("speaker", speaker, 'eid');
    ser.Value("responder", responder, 'eid');
    ser.Value("signal", signal);
    ser.Value("pack", pack);
    ser.Value("responsePack", responsePack);
    ser.Value("seed", seed, 'ui16');
    ser.Value("group", group, 'bool');
}

// SP lets the difficulty pick Korean on Delta; co-op always speaks the game's language.
string CCoopReadability::PackOf(IEntity* entity)
{
    const string pack = Property(entity, "SoundPackAlternative");
    return pack.empty() ? Property(entity, "SoundPack") : pack;
}

void CCoopReadability::UpdateServer(CCoopRules& rules)
{
    if (!g_hookTried && gEnv->pAISystem)
    {
        IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
        while (IEntity* entity = entities->Next())
            if (IPuppetProxy* puppet = PuppetProxy(entity))
            {
                InstallHook(puppet);
                break;
            }
    }
    if (g_requests.empty()) return;
    std::vector<Request> requests;
    requests.swap(g_requests);
    for (const Request& request : requests)
        if (IEntity* entity = Speaker(request.proxy)) Send(rules, entity, request.signal);
}

void CCoopReadability::Send(CCoopRules& rules, IEntity* entity, const string& signal)
{
    IAIObject* ai = entity->GetAI();
    if (!ai || !Alive(entity)) return;
    Params params;
    params.speaker = entity->GetId();
    params.signal = signal;
    params.pack = PackOf(entity);
    const Pack* pack = FindPack(params.pack);
    const Rows* rows = FindRows(pack, signal);
    if (!rows) return; // Most of the AI's own signals have no sound.
    // A group says a line, or lines of one blocking ID, once in the pack's time.
    const int group = ai->GetGroupId();
    const float now = gEnv->pTimer->GetCurrTime();
    string key;
    if (rows->blockId >= 0) key.Format("%d#%d", group, rows->blockId);
    else key.Format("%d:%s", group, signal.c_str());
    float& until = m_blocked[key];
    if (now < until) return;
    until = now + (rows->block >= 0 ? rows->block : pack->block);
    params.seed = uint16(cry_rand() & 0xffff);
    const int count = gEnv->pAISystem->GetGroupCount(group, IAISystem::GROUP_ENABLED);
    params.group = count > 1;
    float nearest = ResponseRange;
    for (int i = 0; params.group && !rows->group.empty() && i < count; ++i)
    {
        IAIObject* member = gEnv->pAISystem->GetGroupMember(group, i, IAISystem::GROUP_ENABLED);
        IEntity* other = member ? member->GetEntity() : nullptr;
        if (!other || other == entity || !Alive(other)) continue;
        const float distance = other->GetWorldPos().GetDistance(entity->GetWorldPos());
        if (distance >= nearest) continue;
        const string otherPack = PackOf(other);
        const Rows* answers = FindRows(FindPack(otherPack), signal);
        if (!answers || answers->response.empty()) continue;
        nearest = distance;
        params.responder = other->GetId();
        params.responsePack = otherPack;
    }
    CryLogAlways("[CrysisCoop] READABILITY server speaker=%s signal=%s pack=%s group=%d responder=%s",
        entity->GetName(), signal.c_str(), params.pack.c_str(), params.group ? 1 : 0,
        params.responder ? gEnv->pEntitySystem->GetEntity(params.responder)->GetName() : "");
    rules.SendReadability(params);
}

const CCoopReadability::Pack* CCoopReadability::FindPack(const string& name)
{
    if (name.empty()) return nullptr;
    string key = name;
    key.MakeLower();
    Pack& pack = m_packs[key];
    if (pack.loaded) return pack.signals.empty() ? nullptr : &pack;
    pack.loaded = true;
    // The pack is an Excel sheet: the base path, then the pack's blocking time,
    // then the signal, sound file, probability, blocking time, blocking ID and
    // type columns, a signal's name only on its first row.
    XmlNodeRef root = gEnv->pSystem->LoadXmlFile(("Libs/Readability/Sound/" + name + ".xml").c_str());
    XmlNodeRef table;
    for (int i = 0; root && !table && i < root->getChildCount(); ++i)
        if (!strcmp(root->getChild(i)->getTag(), "Worksheet")) table = root->getChild(i)->findChild("Table");
    string signal;
    int line = 0;
    for (int i = 0; table && i < table->getChildCount(); ++i)
    {
        XmlNodeRef row = table->getChild(i);
        if (strcmp(row->getTag(), "Row")) continue;
        string cells[6];
        int column = 0;
        for (int j = 0; j < row->getChildCount(); ++j)
        {
            XmlNodeRef cell = row->getChild(j);
            if (strcmp(cell->getTag(), "Cell")) continue;
            int index = 0;
            if (cell->getAttr("ss:Index", index) && index > 0) column = index - 1;
            if (column < 6) cells[column] = CellText(cell);
            ++column;
        }
        ++line;
        if (line == 1) { pack.base = cells[0]; continue; }
        if (line == 2) { pack.block = float(atof(cells[0].c_str())); continue; }
        if (line == 3) continue;
        if (!cells[0].empty()) { signal = cells[0]; signal.MakeLower(); }
        if (signal.empty() || cells[1].empty()) continue;
        Rows& rows = pack.signals[signal];
        if (rows.block < 0 && !cells[3].empty()) rows.block = float(atof(cells[3].c_str()));
        if (rows.blockId < 0 && !cells[4].empty() && isdigit(static_cast<unsigned char>(cells[4][0]))) rows.blockId = atoi(cells[4].c_str());
        string type = cells[5];
        type.MakeLower();
        (type == "group" ? rows.group : type == "response" ? rows.response : rows.alone).push_back(cells[1]);
    }
    CryLogAlways("[CrysisCoop] READABILITY pack=%s signals=%u block=%.1f", name.c_str(), unsigned(pack.signals.size()), pack.block);
    return pack.signals.empty() ? nullptr : &pack;
}

const CCoopReadability::Rows* CCoopReadability::FindRows(const Pack* pack, const string& signal)
{
    if (!pack) return nullptr;
    string key = signal;
    key.MakeLower();
    const auto rows = pack->signals.find(key);
    return rows == pack->signals.end() ? nullptr : &rows->second;
}

bool CCoopReadability::Play(EntityId speaker, const string& file, ESoundSemantic semantic, Voice& voice)
{
    IEntity* entity = gEnv->pEntitySystem->GetEntity(speaker);
    if (!entity || !gEnv->pSoundSystem) return false;
    IEntitySoundProxy* proxy = static_cast<IEntitySoundProxy*>(entity->GetProxy(ENTITY_PROXY_SOUND));
    if (!proxy) proxy = static_cast<IEntitySoundProxy*>(entity->CreateProxy(ENTITY_PROXY_SOUND));
    // The aliens' packs name sound events ("sounds/alien:naked_alien:"), the
    // people's packs dialog files.
    const bool event = IsEvent(file);
    ISound* sound = proxy ? gEnv->pSoundSystem->CreateSound(event ? file.c_str() : (file + ".mp2").c_str(), event
        ? FLAG_SOUND_DEFAULT_3D | FLAG_SOUND_EVENT
        : FLAG_SOUND_3D | FLAG_SOUND_DEFAULT_3D | FLAG_SOUND_16BITS | FLAG_SOUND_VOICE) : nullptr;
    if (!sound) return false;
    sound->SetSemantic(semantic);
    // From the mouth, with the pack's lip sync; an alien's event from its body.
    proxy->PlaySound(sound, event ? Vec3(ZERO) : Vec3(0, 0, 1.6f), FORWARD_DIRECTION, 1.0f, !event);
    voice.sound = sound;
    return true;
}

void CCoopReadability::Speak(EntityId speaker, const string& packName, const string& signal, uint16 seed, bool group,
    bool stop, EntityId responder, const string& responsePack)
{
    IEntity* entity = gEnv->pEntitySystem->GetEntity(speaker);
    const Pack* pack = entity && gEnv->pSoundSystem ? FindPack(packName) : nullptr;
    const Rows* rows = FindRows(pack, signal);
    if (!rows) return;
    Voice& voice = m_voices[speaker];
    // One line at a time from a mouth; pain and death cut in.
    if (Speaking(voice.sound))
    {
        if (!stop) return;
        voice.sound->Stop();
    }
    voice = Voice();
    group = group && !rows->group.empty();
    const std::vector<string>& lines = group ? rows->group : rows->alone.empty() ? rows->group : rows->alone;
    if (lines.empty()) return;
    const string file = pack->base + lines[seed % lines.size()];
    const bool pain = signal == "pain" || signal == "death";
    if (!Play(speaker, file, pain ? eSoundSemantic_AI_Pain_Death : eSoundSemantic_AI_Readability, voice)) return;
    if (group && responder)
    {
        voice.responder = responder;
        voice.responsePack = responsePack;
        voice.signal = signal;
        voice.seed = seed;
    }
    if (!CoopMode::QuietLog())
        CryLogAlways("[CrysisCoop] READABILITY client speaker=%s signal=%s sound=%s", entity->GetName(), signal.c_str(), file.c_str());
}

void CCoopReadability::Receive(const Params& params)
{
    Speak(params.speaker, params.pack, params.signal, params.seed, params.group, false, params.responder, params.responsePack);
}

void CCoopReadability::UpdateClient()
{
    SmartScriptTable queue;
    if (!gEnv->bServer && !gEnv->pScriptSystem->GetGlobalValue("CoopReadabilityQueue", queue))
        gEnv->pScriptSystem->ExecuteBuffer(PainScript, sizeof(PainScript) - 1, "CoopReadability");
    for (int i = 1, count = queue.GetPtr() ? queue->Count() : 0; i <= count; ++i)
    {
        SmartScriptTable entry;
        ScriptHandle id;
        const char* text = nullptr;
        bool stop = false;
        if (!queue->GetAt(i, entry) || !entry->GetValue("id", id) || !entry->GetValue("text", text) || !text) continue;
        entry->GetValue("stop", stop);
        IEntity* entity = gEnv->pEntitySystem->GetEntity(EntityId(id.n));
        IActor* actor = entity ? Actor(entity->GetId()) : nullptr;
        if (!actor || actor->IsPlayer()) continue;
        Speak(entity->GetId(), PackOf(entity), text, uint16(cry_rand() & 0xffff), false, stop, 0, "");
    }
    if (queue.GetPtr()) queue->Clear();
    for (auto it = m_voices.begin(); it != m_voices.end();)
    {
        Voice& voice = it->second;
        if (Speaking(voice.sound)) { ++it; continue; }
        // A group line done, the nearest squadmate answers from his own pack.
        IEntity* responder = voice.responder ? gEnv->pEntitySystem->GetEntity(voice.responder) : nullptr;
        const Pack* pack = responder && Alive(responder) ? FindPack(voice.responsePack) : nullptr;
        const Rows* rows = FindRows(pack, voice.signal);
        if (rows && !rows->response.empty())
        {
            Voice& answer = m_voices[responder->GetId()];
            if (!Speaking(answer.sound))
            {
                answer = Voice();
                const string file = pack->base + rows->response[(voice.seed / 7 + 3) % rows->response.size()];
                if (Play(responder->GetId(), file, eSoundSemantic_AI_Readability_Response, answer))
                    CryLogAlways("[CrysisCoop] READABILITY client response speaker=%s signal=%s sound=%s",
                        responder->GetName(), voice.signal.c_str(), file.c_str());
            }
        }
        it = m_voices.erase(it);
    }
}
