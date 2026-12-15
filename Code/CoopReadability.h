#pragma once
#include <IEntity.h>
#include <ISerialize.h>
#include <ISound.h>
#include <map>
#include <vector>

class CCoopRules;

// What the AI says on its own: the Koreans' calls in a fight, a squadmate's
// remarks, a cry of pain. CryAction plays it from the speaker's pack
// (Libs/Readability/Sound) through the AI proxy, which a headless server, having
// no sound, never reaches. The server catches each readability as the AI system
// asks the proxy for its blocking, keeps the packs' group blocking, and the
// clients play the line on the speaker, where the sound system's dialog
// templates decide how it carries. Pain and death run in each client's own
// actor scripts, so the clients play those themselves.
class CCoopReadability
{
public:
    struct Params
    {
        EntityId speaker = 0, responder = 0;
        string signal, pack, responsePack;
        uint16 seed = 0;
        bool group = false;
        void SerializeWith(TSerialize ser);
    };
    void UpdateServer(CCoopRules& rules);
    void Receive(const Params& params);
    void UpdateClient();
private:
    struct Rows
    {
        std::vector<string> alone, group, response;
        float block = -1;
        int blockId = -1;
    };
    struct Pack { bool loaded = false; string base; float block = 0; std::map<string, Rows> signals; };
    struct Voice
    {
        _smart_ptr<ISound> sound;
        EntityId responder = 0;
        string signal, responsePack;
        uint16 seed = 0;
    };
    const Pack* FindPack(const string& name);
    const Rows* FindRows(const Pack* pack, const string& signal);
    static string PackOf(IEntity* entity);
    void Send(CCoopRules& rules, IEntity* entity, const string& signal);
    void Speak(EntityId speaker, const string& pack, const string& signal, uint16 seed, bool group, bool stop, EntityId responder, const string& responsePack);
    bool Play(EntityId speaker, const string& file, ESoundSemantic semantic, Voice& voice);
    std::map<string, Pack> m_packs;
    std::map<EntityId, Voice> m_voices;
    std::map<string, float> m_blocked;
};
