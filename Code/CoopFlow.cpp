#include "StdAfx.h"
#include "CoopRules.h"
#include "CoopMode.h"
#include "CoopGrunt.h"
#include "Game.h"
#include "Actor.h"
#include "Player.h"
#include "NanoSuit.h"
#include "Nodes/G2FlowBaseNode.h"
#include "HUD/HUD.h"
#include <ILevelSystem.h>
#include <IItemSystem.h>
#include <IMovieSystem.h>
#include <IVehicleSystem.h>
#include <cmath>
#include <map>
#include <set>
#include <vector>

// The server and clients each read their generated local dialog data.
const std::vector<CoopDialogLine>* CoopFindDialog(const string& name)
{
    static std::map<string, std::vector<CoopDialogLine>> table;
    static string loaded;
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    if (!level) return nullptr;
    const string path = string(level->GetLevelInfo()->GetPath()) + "/dialogs.xml";
    if (loaded != path)
    {
        table.clear();
        loaded = path;
        if (XmlNodeRef root = gEnv->pSystem->LoadXmlFile(path.c_str()))
            for (int i = 0; i < root->getChildCount(); ++i)
            {
                XmlNodeRef dialog = root->getChild(i);
                if (!dialog->isTag("Dialog")) continue;
                auto& lines = table[dialog->getAttr("Name")];
                for (int j = 0; j < dialog->getChildCount(); ++j)
                {
                    XmlNodeRef line = dialog->getChild(j);
                    CoopDialogLine entry{ line->getAttr("Sound"), 0, 0, 0 };
                    line->getAttr("Actor", entry.actor);
                    line->getAttr("Delay", entry.delay);
                    line->getAttr("Duration", entry.duration);
                    lines.push_back(entry);
                }
            }
        CryLogAlways("[CrysisCoop] FLOW dialogs loaded count=%u", static_cast<unsigned>(table.size()));
    }
    const auto found = table.find(name);
    return found == table.end() ? nullptr : &found->second;
}

// The prepared level swaps Island's local-player nodes for these. Its graphs run
// only on the headless server, which has neither a local player nor a HUD.
namespace
{
// Pickup callbacks identify the player even if the engine immediately removes
// a duplicate item. The flow graph still compares that item's original ID.
struct PickupOwner { EntityId actor = 0; float time = 0; IEntityClass* type = nullptr; };
std::map<EntityId, PickupOwner> s_pickupOwners;

CCoopRules* Rules() { return static_cast<CCoopRules*>(g_pGame->GetGameRules()); }

class CCoopFirstPlayerNode : public CFlowBaseNode
{
public:
    explicit CCoopFirstPlayerNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopFirstPlayerNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SOutputPortConfig outputs[] = { OutputPortConfig<EntityId>("entityId"), {0} };
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("The living player on the lowest channel");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event == eFE_Initialize)
        {
            m_player = 0;
            info->pGraph->SetRegularlyUpdated(info->myID, true);
            CryLogAlways("[CrysisCoop] FLOW graph started server=%d", gEnv->bServer ? 1 : 0);
        }
        if (event != eFE_Update) return;
        // Graphs start before any client has spawned, and players come and go.
        EntityId player = 0;
        uint16 lowest = 0xffff;
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
            if (actor->IsPlayer() && actor->GetHealth() > 0 && actor->GetChannelId() < lowest)
            {
                lowest = actor->GetChannelId();
                player = actor->GetEntityId();
            }
        if (player == m_player) return;
        m_player = player;
        ActivateOutput(info, 0, player);
    }
private:
    EntityId m_player = 0;
};

// The source ActorSensor watches only the local player. Campaign graphs use it
// for actions by whoever is playing, so listen to every player on the server.
class CCoopActorSensorNode : public CFlowBaseNode, public IPlayerEventListener, public IVehicleEventListener
{
    enum { Enter, Exit, Seat, PickedUp, Dropped, Used, NpcGrabbed, NpcThrown,
        ObjectGrabbed, ObjectThrown, StanceChanged, SpecialMove, Death };
public:
    explicit CCoopActorSensorNode(SActivationInfo*) {}
    ~CCoopActorSensorNode() override { Clear(); }
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopActorSensorNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }

    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Enable"), InputPortConfig_Void("Disable"), {0} };
        static const SOutputPortConfig outputs[] = {
            OutputPortConfig<EntityId>("EnterVehicle"), OutputPortConfig<EntityId>("ExitVehicle"),
            OutputPortConfig<int>("SeatChange"), OutputPortConfig<EntityId>("ItemPickedUp"),
            OutputPortConfig<EntityId>("ItemDropped"), OutputPortConfig<EntityId>("ItemUsed"),
            OutputPortConfig<EntityId>("NPCGrabbed"), OutputPortConfig<EntityId>("NPCThrown"),
            OutputPortConfig<EntityId>("ObjectGrabbed"), OutputPortConfig<EntityId>("ObjectThrown"),
            OutputPortConfig<int>("StanceChanged"), OutputPortConfig<int>("SpecialMove"),
            OutputPortConfig<int>("OnDeath"), {0} };
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Tracks actions by all co-op players");
        config.SetCategory(EFLN_WIP);
    }

    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event == eFE_Initialize)
        {
            Clear();
            m_info = *info;
            m_enabled = false;
            info->pGraph->SetRegularlyUpdated(info->myID, true);
        }
        else if (event == eFE_Activate)
        {
            // A graph can disable this node from inside a player callback. Do
            // not mutate CPlayer's listener vector while it is being iterated.
            if (IsPortActive(info, 1)) m_enabled = false;
            if (IsPortActive(info, 0)) { m_enabled = true; UpdatePlayers(); }
        }
        else if (event == eFE_Update) { if (m_enabled) UpdatePlayers(); else Clear(); }
    }

    void OnEnterVehicle(IActor* actor, const char*, const char*, bool) override
    {
        if (!Watching(actor)) return;
        IVehicle* vehicle = static_cast<CPlayer*>(actor)->GetLinkedVehicle();
        if (!vehicle) return;
        const EntityId id = vehicle->GetEntityId();
        m_playerVehicles[actor->GetEntityId()] = id;
        if (m_vehicles.insert(id).second) vehicle->RegisterVehicleEventListener(this, "CCoopActorSensorNode");
        ActivateOutput(&m_info, Enter, id);
        if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(actor->GetEntityId()))
            ActivateOutput(&m_info, Seat, seat->GetSeatId());
    }
    void OnExitVehicle(IActor* actor) override
    {
        if (!Watching(actor)) return;
        const auto found = m_playerVehicles.find(actor->GetEntityId());
        if (found == m_playerVehicles.end()) return;
        const EntityId vehicle = found->second;
        m_playerVehicles.erase(found);
        ActivateOutput(&m_info, Exit, vehicle);
    }
    void OnToggleThirdPerson(IActor*, bool) override {}
    void OnItemDropped(IActor* actor, EntityId item) override { if (Watching(actor)) ActivateOutput(&m_info, Dropped, item); }
    void OnItemUsed(IActor* actor, EntityId item) override { if (Watching(actor)) ActivateOutput(&m_info, Used, item); }
    void OnItemPickedUp(IActor* actor, EntityId item) override
    {
        if (!Watching(actor)) return;
        IEntity* entity = gEnv->pEntitySystem->GetEntity(item);
        s_pickupOwners[item] = { actor->GetEntityId(), gEnv->pTimer->GetCurrTime(), entity ? entity->GetClass() : nullptr };
        ActivateOutput(&m_info, PickedUp, item);
    }
    void OnStanceChanged(IActor* actor, EStance stance) override { if (Watching(actor)) ActivateOutput(&m_info, StanceChanged, int(stance)); }
    void OnSpecialMove(IActor* actor, ESpecialMove move) override { if (Watching(actor)) ActivateOutput(&m_info, SpecialMove, int(move)); }
    void OnDeath(IActor* actor, bool god) override { if (Watching(actor)) ActivateOutput(&m_info, Death, god ? 1 : 0); }
    void OnObjectGrabbed(IActor* actor, bool grab, EntityId object, bool npc, bool) override
    {
        if (Watching(actor)) ActivateOutput(&m_info, grab ? (npc ? NpcGrabbed : ObjectGrabbed) : (npc ? NpcThrown : ObjectThrown), object);
    }
    void OnVehicleEvent(EVehicleEvent event, const SVehicleEventParams& params) override
    {
        if (event == eVE_PassengerChangeSeat && m_players.count(params.entityId))
            ActivateOutput(&m_info, Seat, params.iParam);
        // A deleted vehicle is no longer addressable; remove it on the next update.
    }

private:
    bool Watching(IActor* actor) const { return m_enabled && actor && m_players.count(actor->GetEntityId()) != 0; }
    void UpdatePlayers()
    {
        if (!gEnv->bServer) return;
        IActorSystem* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
        for (auto it = m_players.begin(); it != m_players.end(); )
            if (!actors->GetActor(*it)) { m_playerVehicles.erase(*it); it = m_players.erase(it); } else ++it;
        IActorIteratorPtr iterator = actors->CreateActorIterator();
        while (IActor* actor = iterator->Next())
            if (actor->IsPlayer() && static_cast<CActor*>(actor)->GetActorClass() == CPlayer::GetActorClassType() &&
                m_players.insert(actor->GetEntityId()).second)
                static_cast<CPlayer*>(actor)->RegisterPlayerEventListener(this);
        IVehicleSystem* vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
        for (auto it = m_vehicles.begin(); it != m_vehicles.end(); )
            if (!vehicles->GetVehicle(*it)) it = m_vehicles.erase(it); else ++it;
        for (auto it = m_playerVehicles.begin(); it != m_playerVehicles.end(); )
            if (!m_vehicles.count(it->second)) it = m_playerVehicles.erase(it); else ++it;
    }
    void Clear()
    {
        if (!g_pGame || !g_pGame->GetIGameFramework()) return;
        IActorSystem* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
        for (EntityId id : m_players)
            if (IActor* actor = actors->GetActor(id)) static_cast<CPlayer*>(actor)->UnregisterPlayerEventListener(this);
        m_players.clear();
        IVehicleSystem* vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
        for (EntityId id : m_vehicles)
            if (IVehicle* vehicle = vehicles->GetVehicle(id)) vehicle->UnregisterVehicleEventListener(this);
        m_vehicles.clear();
        m_playerVehicles.clear();
    }
    SActivationInfo m_info{};
    bool m_enabled = false;
    std::set<EntityId> m_players;
    std::set<EntityId> m_vehicles;
    std::map<EntityId, EntityId> m_playerVehicles;
};

class CCoopPlayDialogNode : public CFlowBaseNode
{
    enum { EIP_Play, EIP_Stop, EIP_Dialog, EIP_StartLine, EIP_Actor1 = 9, ActorCount = 8 };
    enum { EOP_Started, EOP_DoneFOA, EOP_Done, EOP_Aborted, EOP_CurLine, EOP_LastLine, EOP_PlayerAbort };
public:
    explicit CCoopPlayDialogNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopPlayDialogNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        // Only the first ports act; the rest keep the source graphs' bindings valid.
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("Play"), InputPortConfig_Void("Stop"),
            InputPortConfig<string>("dialog_Dialog"), InputPortConfig<int>("StartLine", 0),
            InputPortConfig<int>("AIInterrupt", 0), InputPortConfig<float>("AwareDistance", 0.0f),
            InputPortConfig<float>("AwareAngle", 0.0f), InputPortConfig<float>("AwareTimeout", 0.0f),
            InputPortConfig<int>("Flags", 0),
            InputPortConfig<EntityId>("Actor1", 0), InputPortConfig<EntityId>("Actor2", 0),
            InputPortConfig<EntityId>("Actor3", 0), InputPortConfig<EntityId>("Actor4", 0),
            InputPortConfig<EntityId>("Actor5", 0), InputPortConfig<EntityId>("Actor6", 0),
            InputPortConfig<EntityId>("Actor7", 0), InputPortConfig<EntityId>("Actor8", 0),
            {0}
        };
        static const SOutputPortConfig outputs[] =
        {
            OutputPortConfig_Void("Started"), OutputPortConfig_Void("DoneFOA"), OutputPortConfig_Void("Done"),
            OutputPortConfig_Void("Aborted"), OutputPortConfig<int>("CurLine"),
            // Reckoning links these; a server's line plays out, so no player aborts it.
            OutputPortConfig_Void("LastLine"), OutputPortConfig_Void("PlayerAbort"), {0}
        };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Plays a dialog script on every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        const float now = gEnv->pTimer->GetCurrTime();
        if (event == eFE_Initialize)
        {
            m_lines = nullptr;
            info->pGraph->SetRegularlyUpdated(info->myID, true);
        }
        else if (event == eFE_Activate)
        {
            // As the dialog system's node, Play while a dialog runs stops it and starts
            // again; a dialog of another node keeps talking over it.
            if ((IsPortActive(info, EIP_Stop) || IsPortActive(info, EIP_Play)) && m_lines)
            {
                m_lines = nullptr;
                Rules()->EndDialog(m_session, true);
                ActivateOutput(info, EOP_Aborted, true);
                ActivateOutput(info, EOP_DoneFOA, true);
            }
            if (IsPortActive(info, EIP_Play))
            {
                static int s_sessions = 0;
                m_session = ++s_sessions;
                const string& name = GetPortString(info, EIP_Dialog);
                m_lines = CoopFindDialog(name);
                m_line = GetPortInt(info, EIP_StartLine);
                CryLogAlways("[CrysisCoop] FLOW dialog name=%s lines=%d session=%d", name.c_str(), m_lines ? int(m_lines->size()) : -1, m_session);
                ActivateOutput(info, EOP_Started, true);
                // A start outside the script's lines plays nothing and ends.
                if (m_lines && (m_line < 0 || m_line >= int(m_lines->size()))) m_line = int(m_lines->size());
                m_nextLine = now;
                if (m_lines && m_line < int(m_lines->size()))
                {
                    // The clients play each line from its speaker, unless a player says it.
                    string actors;
                    for (int i = 0; i < ActorCount; ++i)
                    {
                        IEntity* speaker = gEnv->pEntitySystem->GetEntity(GetPortEntityId(info, EIP_Actor1 + i));
                        IActor* actor = speaker ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(speaker->GetId()) : nullptr;
                        if (i) actors += ",";
                        if (speaker && speaker->GetGuid() && !(actor && actor->IsPlayer()))
                        {
                            string guid;
                            guid.Format("%llx", speaker->GetGuid());
                            actors += guid;
                        }
                    }
                    // The first line starts at once.
                    Rules()->StartDialog(m_session, name, m_line, actors);
                }
                else if (!m_lines) ActivateOutput(info, EOP_DoneFOA, true);
            }
        }
        else if (event == eFE_Update && m_lines && now >= m_nextLine)
        {
            if (m_line >= int(m_lines->size()))
            {
                m_lines = nullptr;
                Rules()->EndDialog(m_session, false);
                ActivateOutput(info, EOP_Done, true);
                ActivateOutput(info, EOP_DoneFOA, true);
                return;
            }
            // The server hears no voice; it goes by the localized voice's length. As the dialog
            // system schedules it, a line's delay follows the line (a negative one overlaps the
            // next), and the dialog ends once the last voice has ended.
            const CoopDialogLine& line = (*m_lines)[m_line];
            ActivateOutput(info, EOP_CurLine, m_line);
            const bool last = m_line + 1 == int(m_lines->size());
            if (last) ActivateOutput(info, EOP_LastLine, true);
            ++m_line;
            m_nextLine = now + std::max(line.duration + (last ? std::max(line.delay, 0.0f) : line.delay), 0.0f);
            Rules()->DialogProgress(m_session, m_line);
        }
    }
private:
    const std::vector<CoopDialogLine>* m_lines = nullptr;
    int m_session = 0;
    int m_line = 0;
    float m_nextLine = 0;
};

float LocalVoiceDuration(const string& sound)
{
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    if (!level) return 0;
    const string path = string(level->GetLevelInfo()->GetPath()) + "/dialogs.xml";
    if (XmlNodeRef root = gEnv->pSystem->LoadXmlFile(path.c_str()))
        for (int i = 0; i < root->getChildCount(); ++i)
        {
            XmlNodeRef voice = root->getChild(i);
            if (!voice->isTag("Voice")) continue;
            const char* name = voice->getAttr("Sound");
            if (!name || stricmp(name, sound.c_str()) != 0) continue;
            float duration = 0;
            if (voice->getAttr("Duration", duration) && std::isfinite(duration) && duration > 0)
                return duration;
        }
    return 0;
}

// Sound:Dialog where the graph waits for the voice to end (Assault's Strickland before
// the level ends). Each client plays it from the speaker. The headless server
// emits Done after the length the generator measured for its installed voices.
class CCoopDialogNode : public CFlowBaseNode
{
    enum { EIP_Play, EIP_Stop, EIP_Sound, EIP_Duration };
public:
    explicit CCoopDialogNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopDialogNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("PlayTrigger"), InputPortConfig_Void("StopTrigger"),
            InputPortConfig<string>("sound_SoundName"), InputPortConfig<float>("Duration", 0.0f), {0}
        };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Plays a voice line on every client and reports its end");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        const float now = gEnv->pTimer->GetCurrTime();
        if (event == eFE_Initialize)
        {
            m_end = -1;
            info->pGraph->SetRegularlyUpdated(info->myID, true);
        }
        else if (event == eFE_Activate)
        {
            if (IsPortActive(info, EIP_Stop) && m_end >= 0)
            {
                m_end = -1;
                ActivateOutput(info, 0, true);
            }
            if (IsPortActive(info, EIP_Play))
            {
                // The clients take the line as a dialog script names it: harbor/major_strickland_...
                string sound = GetPortString(info, EIP_Sound);
                const string prefix = "languages/dialog/";
                if (!strnicmp(sound.c_str(), prefix.c_str(), prefix.length())) sound = sound.substr(prefix.length());
                const size_t dot = sound.rfind('.');
                if (dot != string::npos) sound = sound.substr(0, dot);
                string guid;
                if (info->pEntity && info->pEntity->GetGuid()) guid.Format("%llx", info->pEntity->GetGuid());
                Rules()->SendFlowEvent(CCoopRules::eFlow_Line, sound, guid);
                // Old generated maps still carry their measured length on this port.
                const float storedDuration = GetPortFloat(info, EIP_Duration);
                const float duration = std::isfinite(storedDuration) && storedDuration > 0 ? storedDuration : LocalVoiceDuration(sound);
                m_end = now + duration;
                CryLogAlways("[CrysisCoop] FLOW voice sound=%s speaker=%s length=%.2f", sound.c_str(),
                    info->pEntity ? info->pEntity->GetName() : "", duration);
            }
        }
        else if (event == eFE_Update && m_end >= 0 && now >= m_end)
        {
            m_end = -1;
            ActivateOutput(info, 0, true);
        }
    }
private:
    float m_end = -1;
};

class CCoopOverlayNode : public CFlowBaseNode
{
public:
    explicit CCoopOverlayNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("Show"), InputPortConfig_Void("Hide"), InputPortConfig<string>("Message"),
            InputPortConfig<int>("PosX", 400), InputPortConfig<int>("PosY", 300),
            InputPortConfig<Vec3>("Color", Vec3(1, 1, 1)), InputPortConfig<float>("Timeout", 3.0f), {0}
        };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Shows a big overlay message on every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate) return;
        // As HUD:OverlayMsg: the HUD's big overlay with the graph's place, colour and time.
        // A PosX under 100 is a chapter title, which the HUD docks bottom-left.
        if (IsPortActive(info, 0))
        {
            const Vec3 color = GetPortVec3(info, 5);
            string arg;
            arg.Format("%d,%d,%g,%g,%g,%g", GetPortInt(info, 3), GetPortInt(info, 4), color.x, color.y, color.z, GetPortFloat(info, 6));
            Rules()->SendFlowEvent(CCoopRules::eFlow_Message, GetPortString(info, 2), arg);
        }
        else if (IsPortActive(info, 1)) Rules()->SendFlowEvent(CCoopRules::eFlow_Message, "", "hide");
    }
};

class CCoopHudControlNode : public CFlowBaseNode
{
public:
    explicit CCoopHudControlNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("Show"), InputPortConfig_Void("Hide"), InputPortConfig_Void("BootSeq"), InputPortConfig_Void("BreakSeq"),
            InputPortConfig<bool>("AlienInterference", false), InputPortConfig<float>("AlienInterferenceStrength", 1.0f),
            InputPortConfig<bool>("MapNotAvailable", false), {0}
        };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Controls every client's HUD");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate) return;
        static const char* const names[] = { "Show", "Hide", "BootSeq", "BreakSeq" };
        for (int i = 0; i < 4; ++i)
            if (IsPortActive(info, i)) Rules()->SendFlowEvent(CCoopRules::eFlow_Hud, names[i]);
    }
};

class CCoopInterferenceNode : public CFlowBaseNode
{
public:
    explicit CCoopInterferenceNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("Trigger"), InputPortConfig<float>("Distortion", 20.0f), InputPortConfig<float>("Displacement", 10.0f),
            InputPortConfig<float>("Alpha", 1.0f), InputPortConfig<float>("Decay", 0.0f), {0}
        };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("HUD interference on every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0)) return;
        string text;
        text.Format("%f,%f,%f,%f", GetPortFloat(info, 1), GetPortFloat(info, 2), GetPortFloat(info, 3), GetPortFloat(info, 4));
        Rules()->SendFlowEvent(CCoopRules::eFlow_Interference, text);
    }
};

// Sound:MusicLogicControl. Music plays on the clients, each with its own music logic.
class CCoopMusicLogicNode : public CFlowBaseNode
{
public:
    explicit CCoopMusicLogicNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("Start"), InputPortConfig_Void("Stop"), InputPortConfig_Void("SetAll"), InputPortConfig_Void("AddAll"),
            InputPortConfig<float>("SetAI"), InputPortConfig<float>("AddAI"), InputPortConfig<float>("SetPlayer"), InputPortConfig<float>("AddPlayer"),
            InputPortConfig<float>("SetGame"), InputPortConfig<float>("AddGame"), InputPortConfig<float>("SetChange"), InputPortConfig<float>("AddChange"),
            InputPortConfig<float>("SetMultiplier", 1.0f), InputPortConfig<float>("SetAIMultiplier", 1.0f), {0}
        };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("MusicLogic control on every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate) return;
        static const char* names[] = { "Start", "Stop", "SetAll", "AddAll", "SetAI", "AddAI", "SetPlayer", "AddPlayer",
            "SetGame", "AddGame", "SetChange", "AddChange", "SetMultiplier", "SetAIMultiplier" };
        if (IsPortActive(info, 1)) Rules()->SendFlowEvent(CCoopRules::eFlow_MusicLogic, names[1]);
        if (IsPortActive(info, 0)) Rules()->SendFlowEvent(CCoopRules::eFlow_MusicLogic, names[0]);
        for (int i = 4; i <= 13; ++i)
        {
            // SetAll sends every Set value, AddAll every Add value.
            const bool set = i % 2 == 0 || i == 13;
            if (!IsPortActive(info, i) && !IsPortActive(info, set ? 2 : 3)) continue;
            string value;
            value.Format("%f", GetPortFloat(info, i));
            Rules()->SendFlowEvent(CCoopRules::eFlow_MusicLogic, names[i], value);
        }
    }
};

// The graph's equality test has matched the item picked up by one player.
// Preserve the pickup owner instead of addressing the nonexistent server-local player.
class CCoopAddPickupAmmoNode : public CFlowBaseNode
{
public:
    explicit CCoopAddPickupAmmoNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopAddPickupAmmoNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Add"), InputPortConfig<string>("Ammo"),
            InputPortConfig<int>("Amount", 0), InputPortConfig<EntityId>("Item", 0), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Gives ammo to the player who picked up the matched item");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (!gEnv->bServer || event != eFE_Activate || !IsPortActive(info, 0)) return;
        const EntityId item = GetPortEntityId(info, 3);
        const auto owner = s_pickupOwners.find(item);
        const float now = gEnv->pTimer->GetCurrTime();
        if (owner == s_pickupOwners.end() || now < owner->second.time || now - owner->second.time > 30) return;
        IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(owner->second.actor);
        IInventory* inventory = actor ? actor->GetInventory() : nullptr;
        const string& ammo = GetPortString(info, 1);
        IEntityClass* type = gEnv->pEntitySystem->GetClassRegistry()->FindClass(ammo.c_str());
        if (!actor || !actor->IsPlayer() || !inventory || !type) return;
        const int current = inventory->GetAmmoCount(type);
        const int amount = min(max(0, GetPortInt(info, 2)), max(0, inventory->GetAmmoCapacity(type) - current));
        if (!amount) return;
        const int total = current + amount;
        inventory->SetAmmoCount(type, total);
        static_cast<CActor*>(actor)->GetGameObject()->InvokeRMI(CActor::ClSetAmmo(), CActor::AmmoParams(ammo.c_str(), total), eRMI_ToRemoteClients);
        CryLogAlways("[CrysisCoop] FLOW pickup ammo item=%u channel=%u ammo=%s added=%d total=%d",
            item, actor->GetChannelId(), ammo.c_str(), amount, total);
    }
};

// A placed item whose pickup completes an objective (Reckoning's TAC gun): the
// generator links the pickup's match here, and every player gets one.
class CCoopTeamItemNode : public CFlowBaseNode
{
public:
    explicit CCoopTeamItemNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<EntityId>("Item", 0), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Gives every player the picked-up item");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules()) return;
        const EntityId item = GetPortEntityId(info, 1);
        IEntity* entity = gEnv->pEntitySystem->GetEntity(item);
        const auto owner = s_pickupOwners.find(item);
        IEntityClass* type = entity ? entity->GetClass() : owner != s_pickupOwners.end() ? owner->second.type : nullptr;
        if (type) Rules()->ShareItem(type->GetName());
    }
};

class CCoopAddItemNode : public CFlowBaseNode
{
public:
    explicit CCoopAddItemNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("add"), InputPortConfig<string>("item"), InputPortConfig<bool>("Unique", true), {0}
        };
        // As Inventory:AddItem's, which the level's graphs link onwards.
        static const SOutputPortConfig outputs[] = { OutputPortConfig<bool>("out"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Gives an item to every player");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0)) return;
        auto* framework = g_pGame->GetIGameFramework();
        IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
        {
            // Unique adds only what the player lacks (the source node's GetItemByClass check);
            // it is not GiveItem's keepHistory. A second SOCOM would pair the pistols.
            IInventory* inventory = actor->IsPlayer() ? actor->GetInventory() : nullptr;
            IEntityClass* type = gEnv->pEntitySystem->GetClassRegistry()->FindClass(GetPortString(info, 1).c_str());
            if (inventory && (!GetPortBool(info, 2) || !type || !inventory->GetItemByClass(type)))
                framework->GetIItemSystem()->GiveItem(actor, GetPortString(info, 1).c_str(), false, false, true);
        }
        if (gEnv->bServer && Rules()) Rules()->KeepTeamInventory();
        ActivateOutput(info, 0, true);
    }
};

// Inventory:RemoveAllItems outside the level's start: the team is disarmed
// (Awakening's capture). The start's own equipment chain stays with the rules.
class CCoopRemoveAllItemsNode : public CFlowBaseNode
{
public:
    explicit CCoopRemoveAllItemsNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Activate"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig<bool>("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Removes every player's items");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules()) return;
        Rules()->DisarmTeam();
        ActivateOutput(info, 0, true);
    }
};

// Inventory:AddEquipPack after the level's start (Reckoning's Player_Fleet_P2):
// every player's items are replaced by the pack, which a respawn gives back.
class CCoopEquipPackNode : public CFlowBaseNode
{
public:
    explicit CCoopEquipPackNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<string>("equip_Pack"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Gives every player an equipment pack in place of their items");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules()) return;
        Rules()->DisarmTeam();
        auto* framework = g_pGame->GetIGameFramework();
        const string pack = GetPortString(info, 1);
        int players = 0;
        IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
        {
            if (!actor->IsPlayer() || actor->GetHealth() <= 0) continue;
            framework->GetIItemSystem()->GetIEquipmentManager()->GiveEquipmentPack(actor, pack.c_str(), false, true);
            if (IItem* item = static_cast<CActor*>(actor)->GetCurrentItem())
                actor->GetGameObject()->InvokeRMI(CActor::ClSelectItemByName(),
                    CActor::SelectItemParams(item->GetEntity()->GetClass()->GetName()), eRMI_ToRemoteClients);
            ++players;
        }
        Rules()->KeepTeamInventory();
        CryLogAlways("[CrysisCoop] FLOW equip pack=%s players=%d", pack.c_str(), players);
        ActivateOutput(info, 0, true);
    }
};

// An ambient spawner's path completed. Removing its live copy clears
// MakeSpawnable's ownership through OnDestroy; Done reuses its respawn delay.
// Actual combat deaths still take the original Dead output and scoring path.
class CCoopRecycleActorNode : public CFlowBaseNode
{
public:
    explicit CCoopRecycleActorNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<EntityId>("Actor"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Recycles a spawned ambient actor after its flight path finishes");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer) return;
        const EntityId id = GetPortEntityId(info, 1);
        IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id);
        SmartScriptTable spawner;
        IScriptTable* script = actor ? actor->GetEntity()->GetScriptTable() : nullptr;
        if (!actor || actor->IsPlayer() || actor->GetHealth() <= 0 || !script ||
            !script->GetValue("whoSpawnedMe", spawner)) return;
        if (!CoopMode::QuietLog() || gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_alienpos"))
        {
            const Vec3 pos = actor->GetEntity()->GetWorldPos();
            CryLogAlways("[CrysisCoop] FLOW recycle actor=%s health=%d pos=%.1f,%.1f,%.1f",
                actor->GetEntity()->GetName(), actor->GetHealth(), pos.x, pos.y, pos.z);
        }
        gEnv->pEntitySystem->RemoveEntity(id);
        ActivateOutput(info, 0, true);
    }
};

// Game:DamageActor on the local player as a trigger is entered (Reckoning's
// water and jet blast): the players the named triggers last let in, while inside.
// Game:DamageActor killing the local player outside any trigger: a single player fail
// state (Barnes dead at the evacuation point, Exodus' deserting and lost jeeps).
class CCoopTeamFailNode : public CFlowBaseNode
{
public:
    explicit CCoopTeamFailNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<int>("damage", 0),
            InputPortConfig<Vec3>("Position"), {0} };
        config.pInputPorts = inputs;
        config.sDescription = _HELP("Fails the mission for the whole team");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event == eFE_Activate && IsPortActive(info, 0) && gEnv->bServer && Rules())
            Rules()->FailTeam("level fail");
    }
};

// Entity:EntitiesInRange with the local player as Entity1 (Exodus pushes the LTV off the cliff
// once the player is 5 m from it): true while any living player is in range of Entity2 by
// world position, or rides it. It looked at one player, and a seated player's position
// read far away, so the jeep went over with a teammate still inside.
class CCoopTeamInRangeNode : public CFlowBaseNode
{
public:
    explicit CCoopTeamInRangeNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<EntityId>("Entity1"),
            InputPortConfig<EntityId>("Entity2"), InputPortConfig<float>("Range", 1.0f), {0} };
        // Entity:EntitiesInRange's own output names: the level's edges keep them.
        static const SOutputPortConfig outputs[] = { OutputPortConfig<bool>("InRange"), OutputPortConfig_Void("True"),
            OutputPortConfig_Void("False"), OutputPortConfig<float>("Distance"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Whether any living player is within range of Entity2");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer) return;
        IEntity* target = gEnv->pEntitySystem->GetEntity(GetPortEntityId(info, 2));
        if (!target) return;
        const float range = GetPortFloat(info, 3);
        const Vec3 at = target->GetWorldPos();
        float nearest = 1e9f;
        bool near = false;
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
        {
            if (!actor->IsPlayer() || actor->GetHealth() <= 0 || static_cast<CActor*>(actor)->GetSpectatorMode()) continue;
            IVehicle* vehicle = actor->GetLinkedVehicle();
            const float distance = (vehicle && vehicle->GetEntityId() == target->GetId()) ? 0.0f : actor->GetEntity()->GetWorldPos().GetDistance(at);
            nearest = min(nearest, distance);
            near = near || distance <= range;
        }
        ActivateOutput(info, 0, near);
        ActivateOutput(info, near ? 1 : 2, true);
        ActivateOutput(info, 3, nearest);
    }
};

class CCoopDamageEnteredNode : public CFlowBaseNode
{
public:
    explicit CCoopDamageEnteredNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<int>("damage", 0),
            InputPortConfig<Vec3>("Position"), InputPortConfig<string>("Areas"), {0} };
        config.pInputPorts = inputs;
        config.sDescription = _HELP("Damages the players who entered the named triggers");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules()) return;
        const string areas = GetPortString(info, 3);
        for (int start = 0; start < areas.length();)
        {
            int end = areas.find(',', start);
            if (end < 0) end = areas.length();
            const string name = areas.substr(start, end - start);
            start = end + 1;
            // By name and class: Exodus also has an AreaShape named kill_trigger, and names
            // are matched without case.
            IEntity* area = nullptr;
            IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
            while (IEntity* entity = entities->Next())
            {
                const char* className = entity->GetClass()->GetName();
                if (!stricmp(entity->GetName(), name.c_str()) && (!stricmp(className, "AreaTrigger") || !stricmp(className, "ProximityTrigger")))
                {
                    area = entity;
                    break;
                }
            }
            IScriptTable* script = area ? area->GetScriptTable() : nullptr;
            SmartScriptTable who;
            ScriptHandle id;
            int inside = 0;
            if (!script || !script->GetValue("Who", who) || !who->GetValue("id", id)) continue;
            script->GetValue("Entered", inside);
            CActor* actor = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(EntityId(id.n)));
            if (!actor || !actor->IsPlayer() || actor->GetHealth() <= 0 || !inside) continue;
            HitInfo hit(actor->GetEntityId(), actor->GetEntityId(), 0);
            hit.damage = float(GetPortInt(info, 1));
            hit.type = Rules()->GetHitTypeId("normal");
            hit.pos = actor->GetEntity()->GetWorldPos();
            hit.dir = Vec3(0, 0, -1);
            hit.normal = -hit.dir;
            {
                // Reckoning's sea and jet exhaust kill outright; nobody is downed in them.
                CCoopRevive::ForceDeath lethal;
                Rules()->ServerHit(hit);
            }
            CryLogAlways("[CrysisCoop] FLOW damage entered area=%s channel=%u health=%d", name.c_str(), actor->GetChannelId(), actor->GetHealth());
        }
    }
};

// Game:PlayerLink on every player's own client. The attachment must last until
// Unlink: Core's gravity-stream prop travels through the ship during the scene.
class CCoopPlayerLinkNode : public CFlowBaseNode
{
public:
    explicit CCoopPlayerLinkNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Link"), InputPortConfig_Void("Unlink"),
            InputPortConfig<EntityId>("Target"), InputPortConfig<int>("DrawPlayer", 0), InputPortConfig<bool>("KeepTransfromDetach", true), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Linked"), OutputPortConfig_Void("Unlinked"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Links the team to a scene entity until Unlink");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !gEnv->bServer || !Rules()) return;
        if (IsPortActive(info, 1))
        {
            Rules()->LinkTeam(0, GetPortInt(info, 3), GetPortBool(info, 4));
            ActivateOutput(info, 1, true);
        }
        if (!IsPortActive(info, 0)) return;
        IEntity* target = gEnv->pEntitySystem->GetEntity(GetPortEntityId(info, 2));
        if (!target) return;
        Rules()->LinkTeam(target->GetId(), GetPortInt(info, 3), GetPortBool(info, 4));
        ActivateOutput(info, 0, true);
    }
};

// NanoSuit:ModeControl on the local player. The suit's modes live in each
// client's HUD quick menu, so every client applies it to its own suit
// (Awakening's capture breaks the team's suits and repairs them).
class CCoopSuitModeNode : public CFlowBaseNode
{
public:
    explicit CCoopSuitModeNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Add"), InputPortConfig_Void("Remove"),
            InputPortConfig_Void("SetDefect"), InputPortConfig_Void("Repair"), InputPortConfig<int>("Mode", 0), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Controls every player's suit modes");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !gEnv->bServer || !Rules()) return;
        static const char* const names[] = { "Add", "Remove", "SetDefect", "Repair" };
        string mode;
        mode.Format("%d", GetPortInt(info, 4));
        // In the original node's order: adding or removing first, then a defect or its repair.
        for (int port : { 0, 1, 2, 3 })
            if (IsPortActive(info, port) && (port != 1 || !IsPortActive(info, 0)) && (port != 3 || !IsPortActive(info, 2)))
                Rules()->SendFlowEvent(CCoopRules::eFlow_SuitMode, names[port], mode);
    }
};

// NanoSuit:NanoSuit on the local player, for every player; each client sets its
// own suit, which owns the mode. Its outputs report one suit, so the level
// generator converts only nodes that report nothing.
class CCoopNanoSuitNode : public CFlowBaseNode
{
public:
    explicit CCoopNanoSuitNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Cloak"), InputPortConfig_Void("Strength"),
            InputPortConfig_Void("Defense"), InputPortConfig_Void("Speed"), InputPortConfig<float>("Energy", 0.0f),
            InputPortConfig<int>("CloakLevel", 1), InputPortConfig_Void("BreakHUD"), InputPortConfig_Void("RebootHUD"), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Sets every player's suit");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !gEnv->bServer || !Rules()) return;
        // In the original node's order of precedence.
        static const struct { int port; ENanoMode mode; } modes[] = {
            { 0, NANOMODE_CLOAK }, { 3, NANOMODE_SPEED }, { 1, NANOMODE_STRENGTH }, { 2, NANOMODE_DEFENSE } };
        string value;
        for (const auto& mode : modes)
            if (IsPortActive(info, mode.port))
            {
                value.Format("%d", int(mode.mode));
                Rules()->SendFlowEvent(CCoopRules::eFlow_SuitMode, "Select", value);
                break;
            }
        if (IsPortActive(info, 4))
        {
            value.Format("%f", GetPortFloat(info, 4));
            Rules()->SendFlowEvent(CCoopRules::eFlow_SuitMode, "Energy", value);
            // The server owns the energy (ASPECT_NANO_SUIT_ENERGY) and recharges it. Set only on
            // the clients, a full suit stays full on the server, which then never sends again
            // until it changes: the clients showed 0 until the first hit (Contact's beach).
            IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = actors->Next())
                if (actor->IsPlayer())
                    if (CNanoSuit* suit = static_cast<CPlayer*>(actor)->GetNanoSuit())
                        suit->SetSuitEnergy(GetPortFloat(info, 4));
            CryLogAlways("[CrysisCoop] FLOW suit energy=%s", value.c_str());
        }
        if (IsPortActive(info, 5))
        {
            value.Format("%d", GetPortInt(info, 5));
            Rules()->SendFlowEvent(CCoopRules::eFlow_SuitMode, "CloakLevel", value);
        }
    }
};

// NanoSuit:NanoSuitGet on the local player. On the server, check the player who last
// acted (used Reckoning's reactor control rods or entered a trigger), falling back to
// the target entity (Coop:FirstPlayer) if absent or dead.
class CCoopNanoSuitGetNode : public CFlowBaseNode
{
public:
    explicit CCoopNanoSuitGetNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Cloak"), OutputPortConfig_Void("Strength"),
            OutputPortConfig_Void("Defense"), OutputPortConfig_Void("Speed"), OutputPortConfig<float>("Energy"),
            OutputPortConfig<int>("CloakLevel"), {0} };
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Reads the acting player's NanoSuit state on the server");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0)) return;
        IActorSystem* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
        if (!actors) return;
        auto playerOf = [&](EntityId id) -> CPlayer*
        {
            IActor* actor = id ? actors->GetActor(id) : nullptr;
            return actor && actor->IsPlayer() && actor->GetHealth() > 0 &&
                static_cast<CPlayer*>(actor)->GetSpectatorMode() == 0
                ? static_cast<CPlayer*>(actor) : nullptr;
        };
        CPlayer* player = nullptr;
        if (Rules())
        {
            ScriptHandle lastId;
            IScriptTable* script = Rules()->GetEntity()->GetScriptTable();
            if (script && script->GetValue("coopLastEnter", lastId))
                player = playerOf(EntityId(lastId.n));
        }
        if (!player && info->pEntity)
            player = playerOf(info->pEntity->GetId());
        CNanoSuit* suit = player ? player->GetNanoSuit() : nullptr;
        if (!suit) return;
        const int mode = suit->GetMode();
        if (mode == NANOMODE_CLOAK) ActivateOutput(info, 0, true);
        else if (mode == NANOMODE_STRENGTH) ActivateOutput(info, 1, true);
        else if (mode == NANOMODE_DEFENSE) ActivateOutput(info, 2, true);
        else if (mode == NANOMODE_SPEED) ActivateOutput(info, 3, true);
        ActivateOutput(info, 4, suit->GetSuitEnergy());
        ActivateOutput(info, 5, suit->GetCloak() ? int(suit->GetCloak()->GetState()) : 0);
    }
};

// Camera:CameraShake shakes the local view; each client runs it for its own.
// AtPlayer is set by the level generator where the shake is placed at the local player.
class CCoopCameraShakeNode : public CFlowBaseNode
{
public:
    explicit CCoopCameraShakeNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopCameraShakeNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_AnyType("t_Activate"), InputPortConfig<Vec3>("Position"),
            InputPortConfig<float>("Radius", 30.0f), InputPortConfig<float>("Strength", 1.0f), InputPortConfig<float>("Duration", 1.0f),
            InputPortConfig<float>("Frequency", 0.1f), InputPortConfig<bool>("AtPlayer", false), {0} };
        // The source Lua node's Done follows the shake's duration; Onslaught chains its shakes on it.
        static const SOutputPortConfig outputs[] = { OutputPortConfig<bool>("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Shakes every client's view");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        const float now = gEnv->pTimer->GetCurrTime();
        if (event == eFE_Initialize) m_doneAt = -1;
        else if (event == eFE_Update && m_doneAt >= 0 && now >= m_doneAt)
        {
            m_doneAt = -1;
            info->pGraph->SetRegularlyUpdated(info->myID, false);
            ActivateOutput(info, 0, true);
        }
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules()) return;
        const Vec3 position = GetPortVec3(info, 1);
        string values;
        values.Format("%.3f,%.3f,%.3f,%f,%f,%f,%f,%d", position.x, position.y, position.z, GetPortFloat(info, 2), GetPortFloat(info, 3),
            GetPortFloat(info, 4), GetPortFloat(info, 5), GetPortBool(info, 6) ? 1 : 0);
        Rules()->SendFlowEvent(CCoopRules::eFlow_CameraShake, values);
        m_doneAt = now + GetPortFloat(info, 4);
        info->pGraph->SetRegularlyUpdated(info->myID, true);
    }
private:
    float m_doneAt = -1;
};

// Crysis:ItemAnimation on the player's item: a first-person animation, which each
// client plays on its own selected item (the server has no first-person view).
class CCoopItemAnimationNode : public CFlowBaseNode
{
public:
    explicit CCoopItemAnimationNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Activate"), InputPortConfig<EntityId>("ItemId"),
            InputPortConfig<bool>("Busy", true), InputPortConfig<string>("Animation"), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Plays a first-person animation on every client's selected item");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules()) return;
        Rules()->SendFlowEvent(CCoopRules::eFlow_ItemAnimation, GetPortString(info, 3), GetPortBool(info, 2) ? "1" : "0");
    }
};

// Weapon:FireWeapon on a scene's prop weapon (Ascension's opening). Each client spawns that
// weapon itself after the level's graphs have resolved their entities, so the weapon is
// looked up by its level GUID when the scene fires it.
class CCoopSceneFireNode : public CFlowBaseNode
{
public:
    explicit CCoopSceneFireNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig<string>("Weapon"), InputPortConfig<string>("Ammo"),
            InputPortConfig<EntityId>("TargetId"), InputPortConfig<Vec3>("TargetPos"), InputPortConfig<bool>("AlignToTarget"),
            InputPortConfig<bool>("AutoReload"), InputPortConfig_Void("StartFire"), InputPortConfig_Void("StopFire"), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Fires a scene's client-only prop weapon");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || (!IsPortActive(info, 6) && !IsPortActive(info, 7))) return;
        const EntityGUID guid = _strtoui64(GetPortString(info, 0).c_str(), nullptr, 16);
        const EntityId id = guid ? gEnv->pEntitySystem->FindEntityByGuid(guid) : 0;
        IItem* item = id ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(id) : nullptr;
        IWeapon* weapon = item ? item->GetIWeapon() : nullptr;
        if (!weapon) return;
        if (IsPortActive(info, 6))
        {
            if (IEntity* target = gEnv->pEntitySystem->GetEntity(GetPortEntityId(info, 2))) weapon->SetDestinationEntity(target->GetId());
            weapon->StartFire();
        }
        else weapon->StopFire();
        CryLogAlways("[CrysisCoop] SCENE fire weapon=%s %s", item->GetEntity()->GetName(), IsPortActive(info, 6) ? "start" : "stop");
    }
};

// Island's Mission:AttachObject from a scene's Game:ScriptCommand, on each client: an
// entity rides a character's attachment (the grabbed Hawker on the Scout's claw, Jester's
// flashlight in his hand), as ScriptBind_Entity's SetAttachmentObject(0, name, id, -1, 0)
// binds it; no object lets go (ResetAttachment). The headless server draws no character.
class CCoopAttachObjectNode : public CFlowBaseNode
{
public:
    explicit CCoopAttachObjectNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("t_Activate"), InputPortConfig<string>("Character"),
            InputPortConfig<string>("Object"), InputPortConfig<string>("Attachment"), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Binds a scene entity to a character attachment on the clients");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bClient) return;
        IEntity* owner = gEnv->pEntitySystem->FindEntityByName(GetPortString(info, 1).c_str());
        ICharacterInstance* character = owner ? owner->GetCharacter(0) : nullptr;
        IAttachment* attachment = character ? character->GetIAttachmentManager()->GetInterfaceByName(GetPortString(info, 3).c_str()) : nullptr;
        const string& objectName = GetPortString(info, 2);
        IEntity* object = objectName.empty() ? nullptr : gEnv->pEntitySystem->FindEntityByName(objectName.c_str());
        if (attachment && objectName.empty()) attachment->ClearBinding();
        else if (attachment && object)
        {
            CEntityAttachment* binding = new CEntityAttachment();
            binding->SetEntityId(object->GetId());
            attachment->AddBinding(binding);
        }
        CryLogAlways("[CrysisCoop] SCENE attach character=%s object=%s attachment=%s bound=%d",
            GetPortString(info, 1).c_str(), objectName.c_str(), GetPortString(info, 3).c_str(), attachment && (object || objectName.empty()) ? 1 : 0);
    }
};

// A scripted NPC teleport must move its animation origin as well as its physics.
// A normal living snapshot blends the correction, leaving animation-controlled
// idles above the authored seat after the collider pushed them up before setup.
class CCoopActorBeamNode : public CFlowBaseNode
{
public:
    explicit CCoopActorBeamNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Relays a scripted actor teleport without animation blending");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules() || !info->pEntity) return;
        IEntity* entity = info->pEntity;
        IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId());
        if (!actor || actor->IsPlayer()) return;
        string guid, transform;
        const Vec3 pos = entity->GetWorldPos();
        const Quat rot = entity->GetWorldRotation();
        guid.Format("%llx", entity->GetGuid());
        transform.Format("%.4f,%.4f,%.4f,%.6f,%.6f,%.6f,%.6f", pos.x, pos.y, pos.z, rot.w, rot.v.x, rot.v.y, rot.v.z);
        Rules()->SendFlowEvent(CCoopRules::eFlow_ActorBeam, guid, transform);
    }
};

// Added by the level generator beside a graph's Movement:MoveEntityTo: the server
// moves a placed entity (Assault's gates), so the rules send its transform onwards.
class CCoopTrackTransformNode : public CFlowBaseNode
{
public:
    explicit CCoopTrackTransformNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Clients follow the target entity's transform");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if ((event == eFE_Initialize || event == eFE_SetEntityId) && info->pEntity && gEnv->bServer && Rules())
            Rules()->TrackTransform(info->pEntity->GetId());
    }
};

// Added by the level generator beside each Movement:RotateEntityTo on tracked scenery, with
// the same input edges: the original node turns the server's entity, this one tells the
// clients to make the same turn themselves (CCoopRules::RelayRotation).
class CCoopRotateRelayNode : public CFlowBaseNode
{
public:
    explicit CCoopRotateRelayNode(SActivationInfo*) {}
    enum { IN_DESTINATION, IN_DYNAMIC, IN_TIME, IN_START, IN_STOP };
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = {
            InputPortConfig<Vec3>("Destination", _HELP("Rotation in degrees")),
            InputPortConfig<bool>("DynamicUpdate", true),
            InputPortConfig<float>("Time", _HELP("Seconds")),
            InputPortConfig_AnyType("Start"),
            InputPortConfig_AnyType("Stop"),
            {0}
        };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Clients turn the target entity as RotateEntityTo turns it on the server");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !gEnv->bServer || !info->pEntity || !Rules()) return;
        // A child turns in its parent's space; the tracked samples carry those.
        if (info->pEntity->GetParent()) return;
        if (IsPortActive(info, IN_STOP))
        {
            m_active = false;
            Rules()->StopRotation(info->pEntity->GetId());
            return;
        }
        const bool start = IsPortActive(info, IN_START);
        const float now = gEnv->pTimer->GetCurrTime();
        // DynamicUpdate: a new destination mid-turn redirects the rest of it.
        if (!start && !(m_active && now - m_startedAt < m_time && GetPortBool(info, IN_DYNAMIC) && IsPortActive(info, IN_DESTINATION)))
            return;
        if (start)
        {
            m_startedAt = now;
            m_time = GetPortFloat(info, IN_TIME);
        }
        m_active = true;
        const Vec3 degrees = GetPortVec3(info, IN_DESTINATION);
        const Quat target = Quat::CreateRotationXYZ(Ang3(DEG2RAD(degrees.x), DEG2RAD(degrees.y), DEG2RAD(degrees.z)));
        Rules()->RelayRotation(info->pEntity->GetId(), target, std::max(m_time - (now - m_startedAt), 0.0f));
    }
private:
    bool m_active = false;
    float m_startedAt = 0, m_time = 0;
};

// Added by the level generator for an NPC of the source's escort class: the rules lead
// the team with it (CCoopRules::UpdateEscorts).
class CCoopEscortNode : public CFlowBaseNode
{
public:
    explicit CCoopEscortNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("The target NPC escorts the whole team");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if ((event == eFE_Initialize || event == eFE_SetEntityId) && info->pEntity && gEnv->bServer && Rules())
            Rules()->TrackEscort(info->pEntity->GetId());
    }
};

// Inventory:HasItem without a target asks the local player, which a server lacks.
// Here every living player is asked: one without the item makes it False, so a
// level's "give it if missing" (Assault's LAW crates) reaches whoever lacks it.
class CCoopHasItemNode : public CFlowBaseNode
{
public:
    explicit CCoopHasItemNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("check"), InputPortConfig<string>("item"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig<bool>("out"), OutputPortConfig_Void("True"),
            OutputPortConfig_Void("False"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Whether every player (or the target actor) has an item");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0)) return;
        auto* framework = g_pGame->GetIGameFramework();
        const string item = GetPortString(info, 1);
        IEntityClass* itemClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(item.c_str());
        auto has = [&](IActor* actor) { return itemClass && actor->GetInventory() && actor->GetInventory()->GetItemByClass(itemClass); };
        bool all = true;
        int asked = 0;
        if (IActor* target = info->pEntity ? framework->GetIActorSystem()->GetActor(info->pEntity->GetId()) : nullptr)
            all = has(target), asked = 1;
        else
        {
            IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = actors->Next())
                if (actor->IsPlayer() && actor->GetHealth() > 0) { all = all && has(actor); ++asked; }
        }
        if (!asked) return;
        ActivateOutput(info, 0, all);
        ActivateOutput(info, all ? 1 : 2, true);
    }
};

// Clients play the scene; the server only keeps its time for the graph.
class CCoopPlaySequenceNode : public CFlowBaseNode
{
    enum { EIP_Trigger, EIP_Stop, EIP_Sequence };
    enum { EOP_Started, EOP_Done, EOP_Aborted };
public:
    explicit CCoopPlaySequenceNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopPlaySequenceNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("Trigger"), InputPortConfig_Void("Stop"), InputPortConfig<string>("seq_Sequence_File"),
            InputPortConfig<float>("BlendPosSpeed", 0.0f), InputPortConfig<float>("BlendRotSpeed", 0.0f), {0}
        };
        static const SOutputPortConfig outputs[] =
        {
            OutputPortConfig_Void("Started"), OutputPortConfig_Void("Done"), OutputPortConfig_Void("Aborted"), {0}
        };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Plays a sequence for the gathered team");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        const float now = gEnv->pTimer->GetCurrTime();
        if (event == eFE_Initialize)
        {
            m_endsAt = -1;
            m_voteId = 0;
            m_open = false;
            m_loop = XmlNodeRef();
            m_events.Clear();
            Hold(false);
            info->pGraph->SetRegularlyUpdated(info->myID, true);
        }
        else if (event == eFE_Activate)
        {
            const string& name = GetPortString(info, EIP_Sequence);
            if (IsPortActive(info, EIP_Trigger))
            {
                // A headless server has no MovieSystem. Read the same source
                // timeline that the clients load, without constructing a movie.
                ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
                XmlNodeRef data = level ? gEnv->pSystem->LoadXmlFile((string(level->GetLevelInfo()->GetPath()) + "/moviedata.xml").c_str()) : XmlNodeRef();
                data = data ? data->findChild("Mission") : XmlNodeRef();
                data = data ? data->findChild("SequenceData") : XmlNodeRef();
                XmlNodeRef sequence;
                for (int i = 0; data && i < data->getChildCount(); ++i)
                    if (name == data->getChild(i)->getAttr("Name")) sequence = data->getChild(i);
                float start = 0, end = 0;
                int flags = 0;
                if (!sequence || !sequence->getAttr("StartTime", start) || !sequence->getAttr("EndTime", end) || end <= start)
                {
                    CryLogAlways("[CrysisCoop] FLOW sequence missing name=%s", name.c_str());
                    ActivateOutput(info, EOP_Aborted, true);
                    return;
                }
                sequence->getAttr("Flags", flags);
                const bool cutscene = (flags & IAnimSequence::CUT_SCENE) && !(flags & IAnimSequence::NO_ABORT);
                // The scene's own track events drive its graph through dummy triggers,
                // such as the one that brings the squad back as the scene's actors leave.
                // Its Hide and UnHide events change the world too: the wrecked boat no
                // longer blocks the squad's way inland once the intact one is hidden.
                m_events.Clear();
                m_events.Add(sequence, now, true);
                m_name = name;
                // A looping (or open-ended) sequence, such as an idle at a lift's stop, never ends
                // by itself: its graph stops it and goes on from its Done (Reckoning's lifts).
                m_loop = (flags & IAnimSequence::ORT_LOOP) ? sequence : XmlNodeRef();
                m_open = (flags & (IAnimSequence::ORT_LOOP | IAnimSequence::ORT_CONSTANT)) != 0;
                m_length = end - start;
                m_voteId = 0;
                // The source's NO_PLAYER scene keeps its player where the scene put it.
                Hold(cutscene && (flags & IAnimSequence::NO_PLAYER));
                if (cutscene)
                {
                    Rules()->GatherPlayers();
                    m_voteId = Rules()->BeginCutscene(name);
                }
                CryLogAlways("[CrysisCoop] FLOW sequence name=%s found=1 duration=%.3f vote=%d",
                    name.c_str(), end - start, m_voteId);
                // The clients keep the scene on the server's clock, as the events here are.
                string startedAt;
                startedAt.Format("%.3f", g_pGame->GetIGameFramework()->GetServerTime().GetSeconds());
                Rules()->SendFlowEvent(CCoopRules::eFlow_SequenceStart, name, startedAt);
                m_endsAt = now + end - start;
                ActivateOutput(info, EOP_Started, true);
            }
            // Stopped, the source's node is both Done and Aborted: idles go on from Done
            // (Reckoning's lifts), Awakening's capture cancels on Aborted.
            if (IsPortActive(info, EIP_Stop) && m_endsAt >= 0)
            {
                m_endsAt = -1;
                m_loop = XmlNodeRef();
                m_events.Clear();
                Rules()->SendFlowEvent(CCoopRules::eFlow_SequenceStop, m_name, "Aborted");
                Rules()->EndCutscene(m_voteId);
                Hold(false);
                ActivateOutput(info, EOP_Done, true);
                ActivateOutput(info, EOP_Aborted, true);
            }
        }
        if (event == eFE_Update && m_endsAt >= 0) m_events.Update(now);
        // Each pass of a loop replays its events and moves from its first frame.
        if (event == eFE_Update && m_endsAt >= 0 && m_loop && m_length > 0 && now >= m_endsAt)
        {
            const float pass = m_endsAt + m_length * floorf((now - m_endsAt) / m_length);
            m_events.Clear();
            m_events.Add(m_loop, pass, true, false);
            m_events.Update(now);
            m_endsAt = pass + m_length;
        }
        if (event == eFE_Update && m_endsAt >= 0 && ((!m_open && now >= m_endsAt) || Rules()->CutsceneSkipped(m_voteId)))
        {
            const bool skipped = Rules()->CutsceneSkipped(m_voteId);
            m_events.Finish();
            m_endsAt = -1;
            Rules()->SendFlowEvent(CCoopRules::eFlow_SequenceStop, m_name, skipped ? "Skipped" : "");
            Rules()->EndCutscene(m_voteId);
            Hold(false);
            // A skipped cutscene is aborted, as the source's skip key aborts it (CHUD):
            // Awakening's capture stops its whole scene on that and releases the team.
            // Graphs that wait only on Done still go on (e.g. Onslaught's black bars).
            if (skipped) ActivateOutput(info, EOP_Aborted, true);
            ActivateOutput(info, EOP_Done, true);
        }
    }
private:
    void Hold(bool hold)
    {
        if (hold == m_holding || !Rules()) return;
        m_holding = hold;
        Rules()->HoldScenePlayers(hold);
    }
    float m_endsAt = -1;
    float m_length = 0;
    int m_voteId = 0;
    bool m_holding = false;
    bool m_open = false;
    XmlNodeRef m_loop;
    string m_name;
    CCoopSceneEvents m_events;
};

// A scene graph's client copy takes the scene's start and end from here, as the
// server's PlaySequence does not run there: the end turns off the scene's depth
// of field and camera shake.
class CCoopSceneEventsNode : public CFlowBaseNode
{
    enum { EOP_Started, EOP_Done, EOP_Aborted };
public:
    explicit CCoopSceneEventsNode(SActivationInfo* info) : m_info(*info) {}
    ~CCoopSceneEventsNode() { Nodes().erase(this); }
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopSceneEventsNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig<string>("seq_Sequence_File"), {0} };
        static const SOutputPortConfig outputs[] =
        {
            OutputPortConfig_Void("Started"), OutputPortConfig_Void("Done"), OutputPortConfig_Void("Aborted"), {0}
        };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Reports the server's scene on a client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Initialize) return;
        m_info = *info;
        Nodes().insert(this);
    }
    static void Notify(const string& sequence, bool started, bool aborted)
    {
        const std::set<CCoopSceneEventsNode*> nodes = Nodes();
        for (CCoopSceneEventsNode* node : nodes)
            node->Fire(sequence, started ? EOP_Started : aborted ? EOP_Aborted : EOP_Done);
    }
    void Fire(const string& sequence, int output)
    {
        if (sequence.compareNoCase(GetPortString(&m_info, 0)) != 0) return;
        CryLogAlways("[CrysisCoop] FLOW scene client name=%s output=%d", sequence.c_str(), output);
        ActivateOutput(&m_info, output, true);
    }
private:
    static std::set<CCoopSceneEventsNode*>& Nodes() { static std::set<CCoopSceneEventsNode*> nodes; return nodes; }
    SActivationInfo m_info;
};

// What the server's graph passes to a client-only copy of it (the generator's
// SplitClientPresentation): on the server In sends, on a client Out fires with the value.
class CCoopClientRelayNode : public CFlowBaseNode
{
public:
    explicit CCoopClientRelayNode(SActivationInfo* info) : m_info(*info) {}
    ~CCoopClientRelayNode() { Nodes().erase(this); }
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopClientRelayNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_AnyType("In"), InputPortConfig<string>("Relay"), InputPortConfig<bool>("ToEntered", false), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_AnyType("Out"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Passes a server graph's output to the clients' copy of the graph");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event == eFE_Initialize)
        {
            m_info = *info;
            if (!gEnv->bServer) Nodes().insert(this);
        }
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules()) return;
        string value;
        info->pInputPorts[0].GetValueWithConversion(value);
        // An area's own effect (Exodus' SphereFX blur, on while inside): the trigger's Enter and
        // Leave carry the player's id, and only that player's client gets them.
        int channel = 0;
        if (GetPortBool(info, 2))
        {
            EntityId id = 0;
            info->pInputPorts[0].GetValueWithConversion(id);
            IActor* actor = id ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id) : nullptr;
            if (actor && actor->IsPlayer()) channel = int(actor->GetChannelId());
        }
        Rules()->SendFlowEvent(CCoopRules::eFlow_Relay, GetPortString(info, 1), value, channel);
    }
    static void Notify(const string& relay, const string& value)
    {
        const std::set<CCoopClientRelayNode*> nodes = Nodes();
        int fired = 0;
        for (CCoopClientRelayNode* node : nodes)
            fired += node->Fire(relay, value);
        if (!CoopMode::QuietLog())
            CryLogAlways("[CrysisCoop] FLOW relay client id=%s nodes=%d", relay.c_str(), fired);
    }
    int Fire(const string& relay, const string& value)
    {
        if (relay != GetPortString(&m_info, 1)) return 0;
        ActivateOutput(&m_info, 0, value);
        return 1;
    }
private:
    static std::set<CCoopClientRelayNode*>& Nodes() { static std::set<CCoopClientRelayNode*> nodes; return nodes; }
    SActivationInfo m_info;
};

// Game:LocalPlayer in a client-only graph: this client's player, once it has one.
class CCoopLocalPlayerNode : public CFlowBaseNode
{
public:
    explicit CCoopLocalPlayerNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopLocalPlayerNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SOutputPortConfig outputs[] = { OutputPortConfig<EntityId>("entityId"), {0} };
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("This client's player");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event == eFE_Initialize)
        {
            m_player = 0;
            info->pGraph->SetRegularlyUpdated(info->myID, true);
        }
        if (event != eFE_Update) return;
        const EntityId player = g_pGame->GetIGameFramework()->GetClientActorId();
        if (!player || player == m_player) return;
        m_player = player;
        ActivateOutput(info, 0, player);
    }
private:
    EntityId m_player = 0;
};

// Entity:BeamEntity on the local player. A client owns its player's position,
// so the rules move every living player, side by side from the first one.
class CCoopBeamPlayersNode : public CFlowBaseNode
{
public:
    explicit CCoopBeamPlayersNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("Beam"), InputPortConfig<Vec3>("Position"), InputPortConfig<Vec3>("Rotation"),
            InputPortConfig<Vec3>("Scale"), {0}
        };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Beams the whole team");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0)) return;
        const Vec3 position = GetPortVec3(info, 1);
        const Vec3 degrees = GetPortVec3(info, 2);
        const Ang3 angles(DEG2RAD(degrees.x), DEG2RAD(degrees.y), DEG2RAD(degrees.z));
        const Vec3 side = Matrix33::CreateRotationXYZ(angles).GetColumn0();
        std::map<int, CActor*> players;
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
            if (actor->IsPlayer() && actor->GetHealth() > 0) players[actor->GetChannelId()] = static_cast<CActor*>(actor);
        // The point is made for one player. Beside it there may be a cliff or a rock (Paradise's opening ends on a
        // mountainside: players 2 to 4 slid down and got hurt): each of them gets ground that holds them.
        int index = 0;
        std::vector<Vec3> taken;
        for (const auto& player : players)
        {
            const Vec3 wanted = position + side * (1.5f * index) + Vec3(0, 0, 0.15f);
            const Vec3 target = index++ ? CCoopRules::StandBeside(position + Vec3(0, 0, 0.15f), wanted, taken) : wanted;
            taken.push_back(target);
            Rules()->MovePlayer(player.second, target, angles);
            CryLogAlways("[CrysisCoop] FLOW beam channel=%d x=%.3f y=%.3f z=%.3f moved=%.2f", player.first, target.x, target.y, target.z, target.GetDistance(wanted));
        }
        ActivateOutput(info, 0, true);
    }
};

// Set when a scene has placed the team out of a shared staging seat.
static bool g_teamPlacedFromSeat = false;

// Movement:MoveEntityTo and RotateEntityTo on the local player. A client owns its
// player's position, so the rules place the team: the first player at the destination,
// the others beside it across the way it came (Assault: out of the VTOL seat into the
// aisle). Both nodes usually fire together; one placement per frame applies them both.
class CCoopPlacePlayersNode : public CFlowBaseNode
{
public:
    CCoopPlacePlayersNode(SActivationInfo*, bool rotate) : m_rotate(rotate) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig move[] = { InputPortConfig<EntityId>("entityId"), InputPortConfig<Vec3>("Destination"),
            InputPortConfig<bool>("DynamicUpdate", true), InputPortConfig<float>("Speed"), InputPortConfig<float>("EaseDistance"),
            InputPortConfig_Void("Start"), InputPortConfig_Void("Stop"), {0} };
        static const SInputPortConfig rotate[] = { InputPortConfig<EntityId>("entityId"), InputPortConfig<Vec3>("Destination"),
            InputPortConfig<bool>("DynamicUpdate", true), InputPortConfig<float>("Time"),
            InputPortConfig_Void("Start"), InputPortConfig_Void("Stop"), {0} };
        static const SOutputPortConfig moveOut[] = { OutputPortConfig<Vec3>("Current"), OutputPortConfig_Void("OnStart"),
            OutputPortConfig_Void("OnStop"), OutputPortConfig_Void("Finish"), OutputPortConfig_Void("Done"), {0} };
        static const SOutputPortConfig rotateOut[] = { OutputPortConfig<Vec3>("Current"), OutputPortConfig<Vec3>("CurrentRad"),
            OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = m_rotate ? rotate : move;
        config.pOutputPorts = m_rotate ? rotateOut : moveOut;
        config.sDescription = _HELP("Places the whole team");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        const int start = m_rotate ? 4 : 5;
        if (event == eFE_Activate && IsPortActive(info, start) && gEnv->bServer)
        {
            Pending& pending = Shared();
            if (m_rotate) { pending.rotate = true; pending.angles = Ang3(DEG2RAD(GetPortVec3(info, 1))); }
            else { pending.move = true; pending.position = GetPortVec3(info, 1); }
            info->pGraph->SetRegularlyUpdated(info->myID, true);
            if (!m_rotate) ActivateOutput(info, 1, true);
        }
        else if (event == eFE_Update)
        {
            info->pGraph->SetRegularlyUpdated(info->myID, false);
            Apply();
            if (m_rotate) ActivateOutput(info, 2, true);
            else { ActivateOutput(info, 3, true); ActivateOutput(info, 4, true); }
        }
    }
private:
    struct Pending { bool move = false, rotate = false; Vec3 position = Vec3(ZERO); Ang3 angles = Ang3(ZERO); };
    static Pending& Shared() { static Pending pending; return pending; }
    static void Apply()
    {
        Pending& pending = Shared();
        if (!pending.move && !pending.rotate) return;
        std::map<int, CActor*> players;
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
            if (actor->IsPlayer() && actor->GetHealth() > 0) players[actor->GetChannelId()] = static_cast<CActor*>(actor);
        if (!players.empty() && Rules())
        {
            const IEntity* first = players.begin()->second->GetEntity();
            const Vec3 target = pending.move ? pending.position : first->GetWorldPos();
            Vec3 across = target - first->GetWorldPos();
            across.z = 0;
            across = across.GetLengthSquared() > 0.01f ? Vec3(-across.y, across.x, 0).GetNormalized() : first->GetWorldRotation().GetColumn0();
            int index = 0;
            for (const auto& player : players)
            {
                const int step = (index + 1) / 2;
                const Vec3 position = pending.move ? target + across * (index % 2 ? 0.9f : -0.9f) * float(step) : player.second->GetEntity()->GetWorldPos();
                const Ang3 angles = pending.rotate ? pending.angles : Ang3(player.second->GetEntity()->GetWorldRotation());
                Rules()->MovePlayer(player.second, position, angles);
                CryLogAlways("[CrysisCoop] FLOW place channel=%d x=%.3f y=%.3f z=%.3f yaw=%.1f",
                    player.first, position.x, position.y, position.z, RAD2DEG(angles.z));
                ++index;
            }
        }
        if (pending.move) g_teamPlacedFromSeat = true;
        pending = Pending();
    }
    bool m_rotate;
};

class CCoopMovePlayersNode : public CCoopPlacePlayersNode
{
public:
    explicit CCoopMovePlayersNode(SActivationInfo* info) : CCoopPlacePlayersNode(info, false) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopMovePlayersNode(info); }
};

class CCoopRotatePlayersNode : public CCoopPlacePlayersNode
{
public:
    explicit CCoopRotatePlayersNode(SActivationInfo* info) : CCoopPlacePlayersNode(info, true) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopRotatePlayersNode(info); }
};

// Game:PlayerStaging acts on the local player, which a server lacks. A local-space
// limit is taken from the players' facing here, which the team's beam has just set.
class CCoopPlayerStagingNode : public CFlowBaseNode
{
    enum { EIP_Trigger, EIP_LimitDir, EIP_LocalSpace, EIP_LimitYaw, EIP_LimitPitch, EIP_Lock, EIP_Stance };
public:
    explicit CCoopPlayerStagingNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopPlayerStagingNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<Vec3>("ViewLimitDir"),
            InputPortConfig<bool>("InLocalSpace", true), InputPortConfig<float>("ViewLimitYaw"), InputPortConfig<float>("ViewLimitPitch"),
            InputPortConfig<bool>("LockPlayer", false), InputPortConfig<int>("TryStance", -1), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Stages every co-op player: view limits and position lock");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, EIP_Trigger) || !gEnv->bServer || !Rules()) return;
        Vec3 dir = GetPortVec3(info, EIP_LimitDir);
        if (dir.len2() > 0.01f && GetPortBool(info, EIP_LocalSpace))
        {
            IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = actors->Next())
                if (actor->IsPlayer() && actor->GetHealth() > 0) { dir = actor->GetEntity()->GetWorldRotation() * dir; break; }
        }
        if (dir.len2() <= 0.01f) dir.zero();
        // A locked stage is the source's seated first-person scene: it has one seat and
        // one view. Seat the team where the beam put the first player; while locked no
        // player's physics steps (CCoopRules::UpdateSeatFreeze) and
        // teammates are hidden, so they share it unseen.
        // Unlocking puts the others back where the team's beam placed them, so the
        // players do not stand up inside one another once their colliders return.
        std::map<int, CActor*> players;
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
            if (actor->IsPlayer() && actor->GetHealth() > 0) players[actor->GetChannelId()] = static_cast<CActor*>(actor);
        if (GetPortBool(info, EIP_Lock) && !players.empty())
        {
            const IEntity* seat = players.begin()->second->GetEntity();
            const Vec3 position = seat->GetWorldPos();
            const Ang3 angles(seat->GetWorldRotation());
            Seats().clear();
            g_teamPlacedFromSeat = false;
            for (auto it = std::next(players.begin()); it != players.end(); ++it)
            {
                Seats()[it->first] = it->second->GetEntity()->GetWorldPos();
                Rules()->MovePlayer(it->second, position, angles);
            }
            CryLogAlways("[CrysisCoop] FLOW staging seat players=%u x=%.3f y=%.3f z=%.3f",
                unsigned(players.size()), position.x, position.y, position.z);
        }
        else if (!GetPortBool(info, EIP_Lock) && !Seats().empty())
        {
            // The scene already stood the team up (see CCoopPlacePlayersNode).
            if (g_teamPlacedFromSeat) players.clear();
            for (const auto& player : players)
            {
                const auto seat = Seats().find(player.first);
                if (seat == Seats().end()) continue;
                Rules()->MovePlayer(player.second, seat->second, Ang3(player.second->GetEntity()->GetWorldRotation()));
                CryLogAlways("[CrysisCoop] FLOW staging release channel=%d x=%.3f y=%.3f z=%.3f",
                    player.first, seat->second.x, seat->second.y, seat->second.z);
            }
            Seats().clear();
        }
        const int stance = GetPortInt(info, EIP_Stance);
        string staging;
        staging.Format("%.4f,%.4f,%.4f,%.3f,%.3f,%d,%d", dir.x, dir.y, dir.z, GetPortFloat(info, EIP_LimitYaw),
            GetPortFloat(info, EIP_LimitPitch), GetPortBool(info, EIP_Lock) ? 1 : 0, stance < 0 ? int(STANCE_NULL) : stance);
        const bool active = GetPortBool(info, EIP_Lock) || (!dir.IsZero() && GetPortFloat(info, EIP_LimitYaw) != 0 && GetPortFloat(info, EIP_LimitPitch) != 0);
        Rules()->SendStaging(active ? staging : string("0,0,0,0,0,0,-1"), 0, active);
        CryLogAlways("[CrysisCoop] FLOW staging %s", active ? staging.c_str() : "off");
        ActivateOutput(info, 0, true);
    }
private:
    // Shared by the lock and unlock nodes of a scene (they are separate instances).
    static std::map<int, Vec3>& Seats() { static std::map<int, Vec3> seats; return seats; }
};

// AnimatedCharacter:ColliderMode on the local player: a seated scene turns the
// player's collider off so the moving cabin and its crew do not shove the view.
class CCoopColliderModeNode : public CFlowBaseNode
{
public:
    explicit CCoopColliderModeNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopColliderModeNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<int>("ColliderMode", 0), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Sets every co-op player's collider mode");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules()) return;
        Rules()->SetPlayerColliders(GetPortInt(info, 1));
        CryLogAlways("[CrysisCoop] FLOW collider mode=%d", GetPortInt(info, 1));
        ActivateOutput(info, 0, true);
    }
};

// Collider requests on placed actors must reach their client animation/physics too.
class CCoopActorColliderModeNode : public CFlowBaseNode
{
public:
    explicit CCoopActorColliderModeNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopActorColliderModeNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<int>("ColliderMode", 0), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Sets the target actor's collider mode on every peer");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !gEnv->bServer || !Rules()) return;
        Rules()->SetActorCollider(info->pEntity, GetPortInt(info, 1));
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] FLOW actor collider entity=%s mode=%d",
            info->pEntity ? info->pEntity->GetName() : "none", GetPortInt(info, 1));
        ActivateOutput(info, 0, true);
    }
};

// System:SaveGame. A server cannot save a networked game; the level's save
// points become the team's checkpoint instead, see CCoopRules::ReachCheckpoint.
class CCoopCheckpointNode : public CFlowBaseNode
{
public:
    explicit CCoopCheckpointNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("Save"), InputPortConfig_Void("Load"), InputPortConfig<string>("Name"),
            InputPortConfig<string>("Desc"), InputPortConfig_Void("EnableSave"), InputPortConfig_Void("DisableSave"),
            InputPortConfig<bool>("InGameOnly", true), {0}
        };
        // As System:SaveGame's: Awakening's mission flow goes on from SaveDone.
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("SaveDone"), OutputPortConfig_Void("LoadDone"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Moves the team's checkpoint to this save point");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event == eFE_Activate && IsPortActive(info, 0) && gEnv->bServer && Rules())
        {
            Rules()->ReachCheckpoint(GetPortString(info, 2));
            ActivateOutput(info, 0, true);
        }
        // Load is single player's failure (Paradise Lost's kill zone, Barnes dead).
        if (event == eFE_Activate && IsPortActive(info, 1) && gEnv->bServer && Rules())
            Rules()->FailTeam("checkpoint load");
    }
};

class CCoopEntityEventNode : public CFlowBaseNode
{
public:
    explicit CCoopEntityEventNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        // Trigger keeps the value that reached the original entity port (Stop's true,
        // Enable's false, a Light's Active, a volume's Radius): the client converts it
        // to the event's own type, as the original entity node does.
        static const SInputPortConfig inputs[] = { InputPortConfig_AnyType("Trigger"), InputPortConfig<string>("Event"), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Repeats an entity's script event on every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event == eFE_Initialize && info->pEntity) Steps().erase(info->pEntity->GetGuid());
        if (event != eFE_Activate || !IsPortActive(info, 0) || !info->pEntity) return;
        // An InteractiveEntity's bar takes 101 steps (0..100). Island's laptop feeds it from
        // a 0.05 s timer that never stops: every client heard 20 events a second after it.
        const string& name = GetPortString(info, 1);
        if (name == "ResetProgress") Steps()[info->pEntity->GetGuid()] = 0;
        if (name == "SetProgress" && ++Steps()[info->pEntity->GetGuid()] > 101) return;
        string guid;
        guid.Format("%llx", info->pEntity->GetGuid());
        const string forwarded = CCoopRules::EntityEventArg(name, GetPortAny(info, 0));
        const char* entityClass = info->pEntity->GetClass()->GetName();
        if (!stricmp(entityClass, "GravitySphere") || !stricmp(entityClass, "GravityBox") ||
            !stricmp(entityClass, "GravityValve") || !stricmp(entityClass, "AreaBezierVolume") ||
            !stricmp(entityClass, "AnimDoor"))
            Rules()->KeepAreaState(guid, forwarded);
        Rules()->SendFlowEvent(CCoopRules::eFlow_EntityEvent, guid, forwarded);
    }
private:
    static std::map<EntityGUID, int>& Steps() { static std::map<EntityGUID, int> steps; return steps; }
};

// HUD:ProgressBar, drawn on every client's HUD.
class CCoopProgressBarNode : public CFlowBaseNode
{
    enum { EIP_Show, EIP_Hide, EIP_Progress, EIP_Text, EIP_PosX, EIP_PosY, EIP_Align, EIP_LockingAsset };
    enum { EOP_Shown, EOP_Hidden, EOP_Progress };
public:
    explicit CCoopProgressBarNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig_Void("Show"), InputPortConfig_Void("Hide"), InputPortConfig<int>("Progress", 0),
            InputPortConfig<string>("text_Text"), InputPortConfig<float>("PosX", 400.0f), InputPortConfig<float>("PosY", 300.0f),
            InputPortConfig<int>("Align", 0), InputPortConfig<int>("LockingAsset", 0), {0}
        };
        static const SOutputPortConfig outputs[] =
        {
            OutputPortConfig_Void("Show"), OutputPortConfig_Void("Hide"), OutputPortConfig<int>("Progress"), {0}
        };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Shows a progress bar on every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate) return;
        if (IsPortActive(info, EIP_Hide))
        {
            Rules()->SendFlowEvent(CCoopRules::eFlow_Progress, "-1");
            ActivateOutput(info, EOP_Hidden, true);
        }
        if (IsPortActive(info, EIP_Show))
        {
            string layout;
            layout.Format("%d,%d,%d,%d,%s", int(GetPortFloat(info, EIP_PosX)), int(GetPortFloat(info, EIP_PosY)),
                GetPortInt(info, EIP_Align) != 0 ? 1 : 0, GetPortInt(info, EIP_LockingAsset) != 0 ? 1 : 0, GetPortString(info, EIP_Text).c_str());
            Rules()->SendFlowEvent(CCoopRules::eFlow_Progress, "Show", layout);
            CryLogAlways("[CrysisCoop] FLOW progress shown layout=%s", layout.c_str());
            ActivateOutput(info, EOP_Shown, true);
            ActivateOutput(info, EOP_Progress, 0);
        }
        if (IsPortActive(info, EIP_Progress))
        {
            const int progress = GetPortInt(info, EIP_Progress);
            string value;
            value.Format("%d", progress);
            Rules()->SendFlowEvent(CCoopRules::eFlow_Progress, value);
            if (progress < 0) ActivateOutput(info, EOP_Hidden, true);
            else ActivateOutput(info, EOP_Progress, progress);
        }
    }
};

// NanoSuit:FakeMaterial also changes the character's skin attachments, rather than
// just its entity material. Preserve the original operation on each rendering peer.
class CCoopNanoMaterialNode : public CFlowBaseNode
{
public:
    explicit CCoopNanoMaterialNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig<bool>("Asian", false), InputPortConfig_Void("Cloak"),
            InputPortConfig_Void("Strength"), InputPortConfig_Void("Defense"), InputPortConfig_Void("Speed"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs; config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Applies a cinematic character's nanosuit material on every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !info->pEntity || !Rules()) return;
        static const ENanoMode modes[] = { NANOMODE_CLOAK, NANOMODE_STRENGTH, NANOMODE_DEFENSE, NANOMODE_SPEED };
        for (int port = 1; port <= 4; ++port)
            if (IsPortActive(info, port))
            {
                Rules()->SetNanoMaterial(info->pEntity, modes[port - 1], GetPortBool(info, 0));
                ActivateOutput(info, 0, true);
                break;
            }
    }
};

// Entity:Material. The server's change alone never reaches what the clients draw.
class CCoopMaterialNode : public CFlowBaseNode
{
public:
    explicit CCoopMaterialNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig<string>("material"), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Sets an entity's material on the server and every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !info->pEntity) return;
        const string& name = GetPortString(info, 0);
        if (IMaterial* material = gEnv->p3DEngine->GetMaterialManager()->LoadMaterial(name.c_str()))
            info->pEntity->SetMaterial(material);
        string guid;
        guid.Format("%llx", info->pEntity->GetGuid());
        Rules()->SendFlowEvent(CCoopRules::eFlow_Material, guid, name);
        CryLogAlways("[CrysisCoop] FLOW material entity=%s material=%s", info->pEntity->GetName(), name.c_str());
    }
};

// Entity:MaterialParam (lamp glow, emissive colours). A float or colour set on the
// server alone never changes what the clients draw; Get reads as the source does.
class CCoopMaterialParamNode : public CFlowBaseNode
{
public:
    enum EInputs { EIP_Get, EIP_Slot, EIP_SubMtlId, EIP_ParamFloat, EIP_Float, EIP_ParamColor, EIP_Color };
    enum EOutputs { EOP_Float, EOP_Color };
    explicit CCoopMaterialParamNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = {
            InputPortConfig_Void("Get", _HELP("Trigger to get current value")),
            InputPortConfig<int>("Slot", 0, _HELP("Material Slot")),
            InputPortConfig<int>("SubMtlId", 0, _HELP("Sub Material Id")),
            InputPortConfig<string>("ParamFloat", _HELP("Float Parameter to be set/get"), 0,
                _UICONFIG("dt=matparamslot,slot_ref=Slot,sub_ref=SubMtlId,param=float")),
            InputPortConfig<float>("ValueFloat", 0.0f, _HELP("Trigger to set Float value")),
            InputPortConfig<string>("ParamColor", _HELP("Color Parameter to be set/get"), 0,
                _UICONFIG("dt=matparamslot,slot_ref=Slot,sub_ref=SubMtlId,param=vec")),
            InputPortConfig<Vec3>("color_ValueColor", _HELP("Trigger to set Color value")),
            {0} };
        static const SOutputPortConfig outputs[] = {
            OutputPortConfig<float>("ValueFloat", _HELP("Current Float Value")),
            OutputPortConfig<Vec3>("ValueColor", _HELP("Current Color Value")), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.sDescription = _HELP("Set/Get Entity's Material Shader Parameters on the server and every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !info->pEntity) return;
        const bool get = IsPortActive(info, EIP_Get);
        const bool setFloat = IsPortActive(info, EIP_Float);
        const bool setColor = IsPortActive(info, EIP_Color);
        if (!get && !setFloat && !setColor) return;
        const int slot = GetPortInt(info, EIP_Slot);
        const int subMaterial = GetPortInt(info, EIP_SubMtlId);
        const string& paramFloat = GetPortString(info, EIP_ParamFloat);
        const string& paramColor = GetPortString(info, EIP_ParamColor);
        if (setFloat) Rules()->SetMaterialParam(info->pEntity, slot, subMaterial, paramFloat, false, Vec3(GetPortFloat(info, EIP_Float), 0, 0));
        if (setColor) Rules()->SetMaterialParam(info->pEntity, slot, subMaterial, paramColor, true, GetPortVec3(info, EIP_Color));
        if (!get) return;
        IMaterial* material = CCoopRules::MaterialParamTarget(info->pEntity, slot, subMaterial);
        float value = 0;
        Vec3 known(ZERO);
        if (!paramFloat.empty() && material && material->SetGetMaterialParamFloat(paramFloat.c_str(), value, true))
            ActivateOutput(info, EOP_Float, value);
        else if (!paramFloat.empty() && Rules()->KnownMaterialParam(info->pEntity, slot, subMaterial, paramFloat, false, known))
            ActivateOutput(info, EOP_Float, known.x);
        Vec3 color(ZERO);
        if (!paramColor.empty() && material && material->SetGetMaterialParamVec3(paramColor.c_str(), color, true))
            ActivateOutput(info, EOP_Color, color);
        else if (!paramColor.empty() && Rules()->KnownMaterialParam(info->pEntity, slot, subMaterial, paramColor, true, known))
            ActivateOutput(info, EOP_Color, known);
    }
};

// Time:TimeOfDay leaves the headless server's clock untouched, and the rules
// publish that clock to the clients.
class CCoopTimeOfDayNode : public CFlowBaseNode
{
public:
    explicit CCoopTimeOfDayNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Get"), InputPortConfig_Void("Set"),
            InputPortConfig<float>("Time"), InputPortConfig<bool>("ForceUpdate"),
            InputPortConfig_Void("SetSpeed"), InputPortConfig<float>("Speed"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig<float>("CurTime"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Sets the server's time of day");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate) return;
        ITimeOfDay* time = gEnv->p3DEngine->GetTimeOfDay();
        if (IsPortActive(info, 1))
        {
            time->SetTime(GetPortFloat(info, 2), GetPortBool(info, 3));
            if (Rules()) Rules()->OnTimeOfDaySet(GetPortBool(info, 3));
            if (GetPortBool(info, 3) || !CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] FLOW time=%.3f", time->GetTime());
        }
        if (IsPortActive(info, 4))
        {
            ITimeOfDay::SAdvancedInfo advanced;
            time->GetAdvancedInfo(advanced);
            advanced.fAnimSpeed = GetPortFloat(info, 5);
            time->SetAdvancedInfo(advanced);
            if (Rules()) Rules()->OnTimeOfDaySpeed(advanced.fAnimSpeed);
            CryLogAlways("[CrysisCoop] FLOW timeSpeed=%.4f", advanced.fAnimSpeed);
        }
        if (IsPortActive(info, 0)) ActivateOutput(info, 0, time->GetTime());
    }
};

// Environment:MoonDirection on the server's graph; the rules pass it on.
class CCoopMoonDirectionNode : public CFlowBaseNode
{
public:
    explicit CCoopMoonDirectionNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Set"), InputPortConfig<float>("Latitude"),
            InputPortConfig<float>("Longitude"), {0} };
        config.pInputPorts = inputs;
        config.sDescription = _HELP("Sets the moon's direction for every player");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !Rules()) return;
        CryLogAlways("[CrysisCoop] FLOW moon latitude=%.3f longitude=%.3f", GetPortFloat(info, 1), GetPortFloat(info, 2));
        Rules()->SetMoon(GetPortFloat(info, 1), GetPortFloat(info, 2));
    }
};

// The level's start (its spawn point's Spawn, or a Start that opens a scene).
// The server's graphs start before anyone has joined; this waits for the team.
class CCoopTeamStartNode : public CFlowBaseNode
{
public:
    explicit CCoopTeamStartNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopTeamStartNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("output"), OutputPortConfig_Void("Spawn"), {0} };
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Fires once every connected player is in the level");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event == eFE_Initialize)
        {
            m_done = false;
            info->pGraph->SetRegularlyUpdated(info->myID, gEnv->bServer);
        }
        if (event != eFE_Update || m_done || !Rules() || !Rules()->TeamInGame()) return;
        m_done = true;
        info->pGraph->SetRegularlyUpdated(info->myID, false);
        CryLogAlways("[CrysisCoop] FLOW team start");
        ActivateOutput(info, 0, true);
        ActivateOutput(info, 1, true);
    }
private:
    bool m_done = false;
};

// The start graph's own equipment step (its RemoveAllItems, AddEquipPack and
// RestorePlayerInventory chain). The rules give the team the level's pack or
// what each player carried, at the moment the source equips its player.
class CCoopTeamEquipNode : public CFlowBaseNode
{
public:
    explicit CCoopTeamEquipNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopTeamEquipNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Equip"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Equips every player when the level's start graph equips its player");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (!gEnv->bServer || !Rules()) return;
        if (event == eFE_Initialize) Rules()->DeferEquipment();
        if (event == eFE_Activate && IsPortActive(info, 0))
        {
            Rules()->EquipTeam();
            ActivateOutput(info, 0, true);
        }
    }
};

// The campaign's seated start, shared in channel order. With three or four
// players the level's preloaded reserve tank starts behind the first one.
class CCoopStartVTOLNode : public CFlowBaseNode
{
public:
    explicit CCoopStartVTOLNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopStartVTOLNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("sink"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("done"), {0} };
        config.pInputPorts = inputs; config.pOutputPorts = outputs;
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (!gEnv->bServer || !Rules()) return;
        if (event == eFE_Initialize) info->pGraph->SetRegularlyUpdated(info->myID, false);
        if (event == eFE_Activate && IsPortActive(info, 0))
        {
            Rules()->VTOLs().Start();
            info->pGraph->SetRegularlyUpdated(info->myID, true);
        }
        if (event == eFE_Update && Rules()->VTOLs().Ready())
        {
            info->pGraph->SetRegularlyUpdated(info->myID, false);
            ActivateOutput(info, 0, true);
        }
    }
};

class CCoopVTOLSphereNode : public CFlowBaseNode
{
public:
    explicit CCoopVTOLSphereNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopVTOLSphereNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<EntityId>("Entity1"),
            InputPortConfig<EntityId>("Entity2"), InputPortConfig<float>("Range"), {0} };
        config.pInputPorts = inputs;
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (gEnv->bServer && Rules() && event == eFE_Activate)
            Rules()->VTOLs().SetSphere(GetPortFloat(info, 3));
    }
};

class CCoopEnterTeamVehicleNode : public CFlowBaseNode
{
public:
    explicit CCoopEnterTeamVehicleNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopEnterTeamVehicleNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("sink"), InputPortConfig<EntityId>("VehicleId"),
            InputPortConfig<EntityId>("ReserveVehicleId"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Seats the team in the campaign's starting vehicle");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (!gEnv->bServer) return;
        if (event == eFE_Initialize)
        {
            m_entered.clear();
            info->pGraph->SetRegularlyUpdated(info->myID, false);
        }
        if (event == eFE_Activate && IsPortActive(info, 0))
            info->pGraph->SetRegularlyUpdated(info->myID, true);
        if (event != eFE_Update || !Rules() || !Rules()->TeamInGame() || !Rules()->TeamEquipmentReady()) return;
        auto* framework = g_pGame->GetIGameFramework();
        auto* vehicles = framework->GetIVehicleSystem();
        IVehicle* source = vehicles->GetVehicle(GetPortEntityId(info, 1));
        if (!source || !source->GetSeatCount()) return;
        std::map<int, IActor*> players;
        IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
            if (actor->IsPlayer() && actor->GetHealth() > 0 && framework->GetNetChannel(actor->GetChannelId()))
                players[actor->GetChannelId()] = actor;
        const unsigned seats = source->GetSeatCount();
        IVehicle* extra = vehicles->GetVehicle(GetPortEntityId(info, 2));
        if (players.size() > seats && !extra) return;
        if (players.size() > seats)
        {
            extra->GetEntity()->Hide(false);
            if (!m_extraReset)
            {
                // A vehicle loaded hidden may keep its movement off until it is reset after the unhide.
                // Once, and only while nobody sits in it.
                bool occupied = false;
                for (TVehicleSeatId id = 1; id <= TVehicleSeatId(extra->GetSeatCount()); ++id)
                    if (IVehicleSeat* seat = extra->GetSeatById(id))
                        if (seat->GetPassenger()) occupied = true;
                if (!occupied)
                {
                    m_extraReset = true;
                    // The driver's own client simulates the tank: it is reset there too (as the VTOLs are).
                    if (Rules()) Rules()->SendFlowEvent(CCoopRules::eFlow_VTOLReset, extra->GetEntity()->GetName(), "empty");
                    extra->Reset(true);
                    if (IVehicleMovement* movement = extra->GetMovement())
                    {
                        movement->EnableMovementProcessing(true);
                        movement->DisableEngine(false);
                    }
                    m_extraResetAt = gEnv->pTimer->GetCurrTime();
                    CryLogAlways("[CrysisCoop] COOP vehicle reserve %s unhidden and reset", extra->GetEntity()->GetName());
                }
            }
            // The clients reset it when the message arrives. A player seated before that was thrown out again
            // on their own client only (the gunner's view stayed at the start): let the message arrive first.
            if (m_extraReset && gEnv->pTimer->GetCurrTime() - m_extraResetAt < 1.5f) return;
        }
        unsigned index = 0;
        for (const auto& player : players)
        {
            IVehicle* vehicle = index < seats ? source : extra;
            IVehicleSeat* seat = vehicle ? vehicle->GetSeatById(TVehicleSeatId(index % seats + 1)) : nullptr;
            ++index;
            if (m_entered.count(player.second->GetEntityId())) continue;
            if (!seat || (!seat->Enter(player.second->GetEntityId(), false) && seat->GetPassenger() != player.second->GetEntityId())) return;
            m_entered.insert(player.second->GetEntityId());
            if (vehicle == extra && seat->IsDriver())
                if (IVehicleMovement* movement = vehicle->GetMovement())
                    if (!movement->IsPowered()) movement->StartEngine(player.second->GetEntityId());
            CryLogAlways("[CrysisCoop] COOP vehicle start channel=%d vehicle=%s seat=%u", player.first,
                vehicle->GetEntity()->GetName(), unsigned(seat->GetSeatId()));
        }
        info->pGraph->SetRegularlyUpdated(info->myID, false);
        ActivateOutput(info, 0, true);
    }
private:
    std::set<EntityId> m_entered;
    bool m_extraReset = false;
    float m_extraResetAt = -100;
};

// AI:AIAnim with a one-shot signal. The original sets the graph's signal and
// succeeds when the graph leaves its state at the clip's end; the headless
// server has no clips, so the state is never left and the scene stops there
// (Exodus' Keegan on the radio). The clients play the clip and the first to
// finish it reports back (CCoopRules::SvAnimationDone).
class CCoopAIAnimNode : public CFlowBaseNode
{
    enum { Sink, Cancel, Name, Signal };
    enum { Done, Succeed, Fail, Start };
public:
    explicit CCoopAIAnimNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopAIAnimNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_AnyType("sink"), InputPortConfig_AnyType("cancel"),
            InputPortConfig<string>("animstateEx_name"), InputPortConfig<int>("signal", 1), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_AnyType("done"), OutputPortConfig_AnyType("succeed"),
            OutputPortConfig_AnyType("fail"), OutputPortConfig_AnyType("start"), {0} };
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Plays an NPC's one-shot animation on the clients and ends with the clip");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (!gEnv->bServer) return;
        if (event == eFE_Initialize)
        {
            m_count = -1;
            info->pGraph->SetRegularlyUpdated(info->myID, false);
            return;
        }
        if (event == eFE_Activate && IsPortActive(info, Cancel) && m_count >= 0)
        {
            Finish(info, false, "cancelled");
            return;
        }
        if (event == eFE_Activate && IsPortActive(info, Sink))
        {
            CCoopGrunt* grunt = Grunt(info);
            const string name = GetPortString(info, Name);
            if (!grunt || name.empty())
            {
                ActivateOutput(info, Fail, true);
                ActivateOutput(info, Done, true);
                return;
            }
            if (Rules()) Rules()->ForgetAnimation(grunt->GetEntityId());
            grunt->ReplicateAnimation(name.c_str(), true, true, 15.0f);
            m_count = grunt->SignalCount();
            m_name = name;
            m_started = gEnv->pTimer->GetCurrTime();
            info->pGraph->SetRegularlyUpdated(info->myID, true);
            ActivateOutput(info, Start, true);
            return;
        }
        if (event != eFE_Update || m_count < 0) return;
        CCoopGrunt* grunt = Grunt(info);
        if (!grunt || grunt->GetHealth() <= 0)
            Finish(info, false, "dead");
        else if (Rules() && Rules()->AnimationDone(grunt->GetEntityId(), m_count))
            Finish(info, true, "played");
        else if (grunt->SignalCount() != m_count)
            Finish(info, false, "interrupted");
        // No client finished it (none connected, or it left mid-clip).
        else if (gEnv->pTimer->GetCurrTime() - m_started > 30)
            Finish(info, true, "timeout");
    }
private:
    static CCoopGrunt* Grunt(SActivationInfo* info)
    {
        IActor* actor = info->pEntity ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(info->pEntity->GetId()) : nullptr;
        return actor && IsCoopGrunt(info->pEntity) ? static_cast<CCoopGrunt*>(actor) : nullptr;
    }
    void Finish(SActivationInfo* info, bool succeeded, const char* why)
    {
        CryLogAlways("[CrysisCoop] FLOW animation %s entity=%s name=%s after=%.2f", why, info->pEntity ? info->pEntity->GetName() : "-",
            m_name.c_str(), gEnv->pTimer->GetCurrTime() - m_started);
        m_count = -1;
        info->pGraph->SetRegularlyUpdated(info->myID, false);
        ActivateOutput(info, succeeded ? Succeed : Fail, true);
        ActivateOutput(info, Done, true);
    }
    int m_count = -1;
    float m_started = 0;
    string m_name;
};

// Vehicle:VehiclePassenger where the source asks whether its one player got in or
// out (its ActorIn/ActorOut compared to Game:LocalPlayer, or ActorId bound to it).
// Exodus starts Prophet's LTV ride once the player is in. The team rides together:
// ActorIn gives the first player once every living player is aboard, ActorOut once
// one of them gets out again. ActorInTrigger seats the whole team, the first player
// (ActorId) at SeatId as the source seats its player; ActorOutTrigger unloads it.
class CCoopTeamPassengerNode : public CFlowBaseNode
{
    enum { InTrigger, OutTrigger, ActorIdPort, SeatIdPort };
    enum { ActorIn, ActorOut };
public:
    explicit CCoopTeamPassengerNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopTeamPassengerNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("ActorInTrigger"), InputPortConfig_Void("ActorOutTrigger"),
            InputPortConfig<EntityId>("ActorId"), InputPortConfig<int>("SeatId"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig<EntityId>("ActorIn"), OutputPortConfig<EntityId>("ActorOut"), {0} };
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("The whole team getting in or out of a vehicle");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (!gEnv->bServer) return;
        if (event == eFE_Initialize)
        {
            m_aboard.clear();
            m_allIn = false;
            m_rideDone = false;
            m_waitSince = m_lastForce = 0;
            info->pGraph->SetRegularlyUpdated(info->myID, true);
            return;
        }
        IVehicle* vehicle = info->pEntity ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(info->pEntity->GetId()) : nullptr;
        if (!vehicle) return;
        std::vector<CActor*> team;
        CActor* first = nullptr;
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
        {
            CActor* player = static_cast<CActor*>(actor);
            if (!actor->IsPlayer() || actor->GetHealth() <= 0 || player->GetSpectatorMode()) continue;
            team.push_back(player);
            if (!first || actor->GetChannelId() < first->GetChannelId()) first = player;
        }
        if (event == eFE_Activate && IsPortActive(info, InTrigger))
        {
            m_rideDone = false;
            m_waitSince = m_lastForce = 0;
        }
        if (event == eFE_Activate && IsPortActive(info, InTrigger))
            SeatTeam(vehicle, team, GetPortEntityId(info, ActorIdPort) ? GetPortEntityId(info, ActorIdPort) : first ? first->GetEntityId() : 0,
                TVehicleSeatId(GetPortInt(info, SeatIdPort)));
        if (event == eFE_Activate && IsPortActive(info, OutTrigger))
            for (CActor* player : team)
                if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(player->GetEntityId())) seat->Exit(false);
        if (event != eFE_Update || !first) return;
        CCoopRules* rules = Rules();
        const EntityId vehId = vehicle->GetEntityId();
        std::set<EntityId> aboard;
        for (CActor* player : team)
            if (player->GetLinkedVehicle() == vehicle || (rules && rules->IsPlayerTransferringToVehicle(player->GetEntityId(), vehId)))
                aboard.insert(player->GetEntityId());
        // A vehicle too small for the team (Exodus' one-seat AA gun) counts once its seats are full.
        bool full = !aboard.empty();
        for (TVehicleSeatId id = 1; full && id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
            if (IVehicleSeat* seat = vehicle->GetSeatById(id))
                full = seat->GetPassenger() != 0 || (rules && rules->IsSeatReservedByTransfer(vehId, id));   // a locked seat may open a moment later: it is not "full"
        bool allIn = aboard.size() == team.size() || full;
        // Seats that refuse a player standing outside (Exodus' LTV seats 2 and 3 show free yet cannot be boarded):
        // after a while the server moves the others in through the staged transfer, and if even that fails
        // the ride goes on once every player who could board has.
        if (!allIn && !aboard.empty() && !m_rideDone)
        {
            const float now = gEnv->pTimer->GetCurrTime();
            if (m_waitSince <= 0) m_waitSince = now;
            if (now - m_waitSince > 12 && now - m_lastForce > 6 && rules)
            {
                m_lastForce = now;
                for (CActor* player : team)
                {
                    if (aboard.count(player->GetEntityId())) continue;
                    IVehicleSeat* seat = FreeSeat(vehicle, nullptr);
                    if (!seat) break;
                    CCoopRevive::GetUp(player->GetEntityId());
                    const bool moved = rules->TransferPlayerSeat(player->GetEntityId(), vehicle, seat->GetSeatId());
                    if (moved) m_forced.insert(player->GetEntityId());
                    CryLogAlways("[CrysisCoop] FLOW team force seat vehicle=%s player=%u seat=%d transfer=%d", vehicle->GetEntity()->GetName(),
                        unsigned(player->GetEntityId()), int(seat->GetSeatId()), moved ? 1 : 0);
                }
            }
            if (now - m_waitSince > 45 && m_lastForce > 0)
            {
                CryLogAlways("[CrysisCoop] FLOW team ride proceeds with %u of %u players aboard (the other seats refuse boarding)", unsigned(aboard.size()), unsigned(team.size()));
                allIn = true;
                m_left.clear();
                for (CActor* player : team)
                    if (!aboard.count(player->GetEntityId())) m_left.insert(player->GetEntityId());
            }
        }
        else if (allIn || aboard.empty()) { m_waitSince = 0; m_lastForce = 0; }
        // Players who could not board join the team again once the ride stands still.
        if ((!m_left.empty() || !m_forced.empty()) && rules)
        {
            const float now = gEnv->pTimer->GetCurrTime();
            if (now - m_lastCatchUp > 3)
            {
                m_lastCatchUp = now;
                pe_status_dynamics dynamics;
                IPhysicalEntity* body = vehicle->GetEntity()->GetPhysics();
                const bool still = body && body->GetStatus(&dynamics) && dynamics.v.GetLength() < 1.5f;
                m_stillTicks = still ? m_stillTicks + 1 : 0;
                if (m_rideDone && vehicle->GetEntity()->GetWorldPos().GetDistance(m_rideOrigin) > 60) m_hasDriven = true;
                // Only after the vehicle has really driven away and stood still for 15 s (or, if it never moves, 2 minutes).
                const bool arrived = m_hasDriven ? m_stillTicks >= 5 : m_stillTicks >= 40;
                // Players we seated (their own X may not work in that seat) are let out once the vehicle has stood still for good.
                if (m_rideDone && arrived)
                    for (EntityId id : m_forced)
                        if (IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id))
                            if (actor->GetLinkedVehicle() == vehicle)
                                if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(id))
                                {
                                    seat->Exit(false, true);
                                    CryLogAlways("[CrysisCoop] FLOW team ride: player %u let out of the stopped vehicle", unsigned(id));
                                }
                if (m_rideDone && arrived) m_forced.clear();
                for (auto it = m_left.begin(); m_rideDone && arrived && it != m_left.end(); )
                {
                    CActor* player = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(*it));
                    if (!player || player->GetHealth() <= 0) { it = m_left.erase(it); continue; }
                    const Matrix34 tm = vehicle->GetEntity()->GetWorldTM();
                    if (!player->GetLinkedVehicle() && player->GetEntity()->GetWorldPos().GetDistance(tm.GetTranslation()) > 25)
                    {
                        rules->MovePlayer(player, tm.GetTranslation() + tm.GetColumn0() * 4.0f + Vec3(0, 0, 1.0f), Ang3(tm));
                        CryLogAlways("[CrysisCoop] FLOW team ride: left-out player %u placed beside the stopped vehicle", unsigned(*it));
                        it = m_left.erase(it);
                    }
                    else ++it;
                }
            }
        }
        if (!allIn)
        {
            // Why a ride waits: every seat's state, every 10 s.
            const float now = gEnv->pTimer->GetCurrTime();
            if (now - m_seatLog > 10)
            {
                m_seatLog = now;
                for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
                    if (IVehicleSeat* seat = vehicle->GetSeatById(id))
                        CryLogAlways("[CrysisCoop] FLOW team seat vehicle=%s seat=%d passenger=%u locked=%d driver=%d reserved=%d aboard=%u/%u",
                            vehicle->GetEntity()->GetName(), int(id), unsigned(seat->GetPassenger()), seat->IsLocked() ? 1 : 0, seat->IsDriver() ? 1 : 0,
                            rules && rules->IsSeatReservedByTransfer(vehId, id) ? 1 : 0, unsigned(aboard.size()), unsigned(team.size()));
            }
        }
        const TVehicleSeatId requiredSeat = TVehicleSeatId(GetPortInt(info, SeatIdPort));
        if (allIn && requiredSeat)
        {
            IVehicleSeat* seat = vehicle->GetSeatById(requiredSeat);
            const EntityId p = seat ? seat->GetPassenger() : 0;
            IActor* occupant = p ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(p) : nullptr;
            allIn = occupant && occupant->IsPlayer() && occupant->GetHealth() > 0 && !static_cast<CActor*>(occupant)->GetSpectatorMode();
        }
        // Someone who was aboard got out (not a player who joined, came back to life outside, or is transferring seats).
        bool left = false;
        for (EntityId id : m_aboard)
            if (!aboard.count(id))
                if (IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id))
                    left = left || (actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode());
        m_aboard.swap(aboard);
        if (allIn && !m_allIn && !m_rideDone)
        {
            m_allIn = true;
            m_rideDone = true;   // players who get out later are not forced back in
            m_rideOrigin = vehicle->GetEntity()->GetWorldPos();
            m_hasDriven = false;
            // Whoever is not aboard when the ride starts joins the team again once the vehicle stands still.
            // (m_aboard holds this update's players now; "aboard" was swapped to the last update's.)
            m_left.clear();
            for (CActor* player : team)
                if (!m_aboard.count(player->GetEntityId())) m_left.insert(player->GetEntityId());
            CryLogAlways("[CrysisCoop] FLOW team aboard vehicle=%s players=%u", vehicle->GetEntity()->GetName(), unsigned(team.size()));
            ActivateOutput(info, ActorIn, first->GetEntityId());
        }
        else if (m_allIn && left)
        {
            m_allIn = false;
            CryLogAlways("[CrysisCoop] FLOW team left vehicle=%s aboard=%u/%u", vehicle->GetEntity()->GetName(), unsigned(m_aboard.size()),
                unsigned(team.size()));
            ActivateOutput(info, ActorOut, first->GetEntityId());
        }
    }
private:
    // A free passenger seat other than the one reserved (and not already targeted by a pending transfer).
    static IVehicleSeat* FreeSeat(IVehicle* vehicle, IVehicleSeat* reserved)
    {
        CCoopRules* rules = Rules();
        const EntityId vehId = vehicle->GetEntityId();
        for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
            if (IVehicleSeat* seat = vehicle->GetSeatById(id))
                if (seat != reserved && !seat->IsDriver() && !seat->GetPassenger() && !seat->IsLocked() &&
                    (!rules || !rules->IsSeatReservedByTransfer(vehId, id)))
                    return seat;
        return nullptr;
    }
    static void SeatTeam(IVehicle* vehicle, const std::vector<CActor*>& team, EntityId lead, TVehicleSeatId leadSeat)
    {
        CCoopRules* rules = Rules();
        const EntityId vehId = vehicle->GetEntityId();
        IVehicleSeat* wanted = leadSeat ? vehicle->GetSeatById(leadSeat) : nullptr;
        auto isLivingPlayer = [](EntityId id) {
            IActor* actor = id ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id) : nullptr;
            return actor && actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode();
        };
        auto wantedHasPlayer = [&]() {
            return wanted && (isLivingPlayer(wanted->GetPassenger()) || (rules && rules->IsSeatReservedByTransfer(vehId, leadSeat)));
        };
        // If seating into a non-driver seat (e.g. gunner seat for an AI-driven ride),
        // move any player out of the driver seat via a staged transfer so the AI driver is never blocked.
        if (wanted && !wanted->IsDriver())
            for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
            {
                IVehicleSeat* seat = vehicle->GetSeatById(id);
                if (!seat || !seat->IsDriver() || !isLivingPlayer(seat->GetPassenger())) continue;
                const EntityId driverPlayer = seat->GetPassenger();
                TVehicleSeatId dest = InvalidVehicleSeatId;
                if (!wantedHasPlayer() && !wanted->GetPassenger() && !wanted->IsLocked()) dest = leadSeat;
                else if (IVehicleSeat* free = FreeSeat(vehicle, wantedHasPlayer() ? nullptr : wanted)) dest = free->GetSeatId();
                if (rules && dest) rules->TransferPlayerSeat(driverPlayer, vehicle, dest);
                else seat->Exit(false, true);
            }
        // Ensure a living player occupies wanted without displacing a teammate already sitting there.
        if (wanted && !wantedHasPlayer() && !wanted->GetPassenger() && !wanted->IsLocked())
        {
            EntityId chosen = 0;
            if (isLivingPlayer(lead) && (!rules || !rules->IsPlayerTransferringToVehicle(lead, vehId))) chosen = lead;
            else
                for (CActor* player : team)
                    if (!rules || !rules->IsPlayerTransferringToVehicle(player->GetEntityId(), vehId))
                    { chosen = player->GetEntityId(); break; }
            if (chosen)
            {
                if (rules) rules->TransferPlayerSeat(chosen, vehicle, leadSeat);
                else wanted->Enter(chosen, false);
            }
        }
        int seated = 0;
        for (CActor* player : team)
        {
            CCoopRevive::GetUp(player->GetEntityId());
            const EntityId pid = player->GetEntityId();
            if (player->GetLinkedVehicle() == vehicle || (rules && rules->IsPlayerTransferringToVehicle(pid, vehId)))
            { ++seated; continue; }
            IVehicleSeat* seat = FreeSeat(vehicle, wantedHasPlayer() ? nullptr : wanted);
            if (seat && seat->Enter(pid, false)) ++seated;
        }
        CryLogAlways("[CrysisCoop] FLOW team seated vehicle=%s seated=%d/%u lead=%u", vehicle->GetEntity()->GetName(), seated,
            unsigned(team.size()), unsigned(lead));
    }
    std::set<EntityId> m_aboard;
    bool m_allIn = false, m_rideDone = false;
    float m_waitSince = 0, m_lastForce = 0, m_lastCatchUp = 0, m_seatLog = 0;
    std::set<EntityId> m_left, m_forced;
    int m_stillTicks = 0;
    bool m_hasDriven = false;
    Vec3 m_rideOrigin = Vec3(ZERO);
};

// Vehicle:VehicleSeat where the source compares passengerId against Game:LocalPlayer
// (Exodus' PlayerInGunnerSeat checks). In co-op, gunner-seat checks succeed once every
// living player is aboard and any living player sits in that seat; non-gunner checks fire
// only while no living player sits in a gunner seat so teammates in passenger seats do not
// clear PlayerInGunnerSeat.
class CCoopTeamSeatNode : public CFlowBaseNode, public IVehicleEventListener
{
    enum { SeatIdPort, SeatNamePort, IsDriverPort, LockPort };
    enum { OutPassengerId };
public:
    explicit CCoopTeamSeatNode(SActivationInfo*) {}
    ~CCoopTeamSeatNode() override { Detach(); }
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopTeamSeatNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = {
            InputPortConfig<int>("seatId", 0), InputPortConfig<string>("seatName", ""),
            InputPortConfig<bool>("isDriverSeat", false), InputPortConfig<bool>("lock", false), {0}
        };
        static const SOutputPortConfig outputs[] = { OutputPortConfig<EntityId>("passengerId"), {0} };
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Team-aware seat check for vehicles comparing passengerId with the local player");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (!gEnv->bServer) return;
        m_info = *info;
        if (event == eFE_Initialize)
        {
            m_active = false;
            m_rideStarted = false;
            Attach(info->pEntity);
            info->pGraph->SetRegularlyUpdated(info->myID, true);
            return;
        }
        if (event == eFE_SetEntityId)
        {
            m_active = false;
            Attach(info->pEntity);
            return;
        }
        if (event == eFE_Update)
        {
            if (!m_vehicleId && info->pEntity) Attach(info->pEntity);
            Evaluate();
        }
    }
    void OnVehicleEvent(EVehicleEvent event, const SVehicleEventParams&) override
    {
        if (event == eVE_PreVehicleDeletion || event == eVE_VehicleDeleted)
        {
            m_vehicleId = 0;
            m_active = false;
            return;
        }
        if (event == eVE_PassengerEnter || event == eVE_PassengerExit || event == eVE_PassengerChangeSeat)
            Evaluate();
    }
private:
    void Attach(IEntity* entity)
    {
        const EntityId next = entity ? entity->GetId() : 0;
        if (next == m_vehicleId) return;
        Detach();
        if (!next) return;
        if (IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(next))
        {
            vehicle->RegisterVehicleEventListener(this, "CCoopTeamSeatNode");
            m_vehicleId = next;
        }
    }
    void Detach()
    {
        if (!m_vehicleId) return;
        if (IVehicleSystem* vs = g_pGame && g_pGame->GetIGameFramework() ? g_pGame->GetIGameFramework()->GetIVehicleSystem() : nullptr)
            if (IVehicle* vehicle = vs->GetVehicle(m_vehicleId))
                vehicle->UnregisterVehicleEventListener(this);
        m_vehicleId = 0;
    }
    IVehicleSeat* TargetSeat(IVehicle* vehicle)
    {
        const int id = GetPortInt(&m_info, SeatIdPort);
        if (id > 0) return vehicle->GetSeatById(TVehicleSeatId(id));
        const string& name = GetPortString(&m_info, SeatNamePort);
        if (!name.empty())
            if (TVehicleSeatId found = vehicle->GetSeatId(name.c_str()))
                return vehicle->GetSeatById(found);
        return nullptr;
    }
    void Evaluate()
    {
        if (!m_vehicleId || !m_info.pGraph) return;
        IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(m_vehicleId);
        if (!vehicle) { m_active = false; return; }
        IVehicleSeat* seat = TargetSeat(vehicle);
        if (!seat) { m_active = false; return; }
        std::vector<CActor*> team;
        CActor* first = nullptr;
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
        {
            CActor* player = static_cast<CActor*>(actor);
            if (!actor->IsPlayer() || actor->GetHealth() <= 0 || player->GetSpectatorMode()) continue;
            team.push_back(player);
            if (!first || actor->GetChannelId() < first->GetChannelId()) first = player;
        }
        if (!first) { m_active = false; return; }
        CCoopRules* rules = Rules();
        std::set<EntityId> aboard;
        for (CActor* player : team)
            if (player->GetLinkedVehicle() == vehicle || (rules && rules->IsPlayerTransferringToVehicle(player->GetEntityId(), m_vehicleId)))
                aboard.insert(player->GetEntityId());
        bool full = !aboard.empty();
        for (TVehicleSeatId id = 1; full && id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
            if (IVehicleSeat* s = vehicle->GetSeatById(id))
                full = s->GetPassenger() != 0 || (rules && rules->IsSeatReservedByTransfer(m_vehicleId, id));
        const bool allIn = aboard.size() == team.size() || full;
        auto isLivingPlayer = [&](EntityId id) {
            if (!id) return false;
            for (CActor* player : team) if (player->GetEntityId() == id) return true;
            return false;
        };
        auto isGunnerSeat = [](IVehicleSeat* s) {
            return s && !s->IsDriver() && (s->IsGunner() || (s->GetSeatName() && stricmp(s->GetSeatName(), "gunner") == 0));
        };
        const bool inThisSeat = isLivingPlayer(seat->GetPassenger());
        bool matched = false;
        if (allIn && inThisSeat)
        {
            if (isGunnerSeat(seat)) matched = true;
            else
            {
                bool gunnerOccupied = false;
                for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
                    if (IVehicleSeat* s = vehicle->GetSeatById(id))
                        if (isGunnerSeat(s) && (isLivingPlayer(s->GetPassenger()) || (rules && rules->IsSeatReservedByTransfer(m_vehicleId, id))))
                        { gunnerOccupied = true; break; }
                matched = !gunnerOccupied;
            }
        }
        if (matched && !m_active)
        {
            m_active = true;
            CryLogAlways("[CrysisCoop] FLOW team seat matched vehicle=%s seat=%d players=%u",
                vehicle->GetEntity()->GetName(), int(seat->GetSeatId()), unsigned(team.size()));
            ActivateOutput(&m_info, OutPassengerId, first->GetEntityId());
        }
        else if (!matched) m_active = false;
        // The ride waits for the whole team and a gunner; say so (Exodus' LTV: nothing showed).
        if (matched) m_rideStarted = true;
        if (!matched && !m_rideStarted && isGunnerSeat(seat) && !aboard.empty() && rules)
        {
            const float now = gEnv->pTimer->GetCurrTime();
            if (now >= m_nextHint)
            {
                m_nextHint = now + 5.0f;
                rules->SendTextMessage(eTextMessageCenter, !allIn ? "Waiting for every player to board" :
                    "One player must take the gunner seat");
            }
        }
    }
    SActivationInfo m_info;
    EntityId m_vehicleId = 0;
    bool m_active = false;
    float m_nextHint = 0;
    bool m_rideStarted = false; // after the ride set off, the seats change without a hint
};

// Input:ActionFilter for vehicle_no_seat_change_and_exit. Relays the filter state to every
// client (including late joiners), where it applies only while that client is in a vehicle.
class CCoopActionFilterNode : public CFlowBaseNode
{
    enum { FilterPort, EnablePort, DisablePort };
    enum { OutEnabled, OutDisabled };
public:
    explicit CCoopActionFilterNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopActionFilterNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = {
            InputPortConfig<string>("Filter", ""),
            InputPortConfig_Void("Enable"), InputPortConfig_Void("Disable"), {0}
        };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Enabled"), OutputPortConfig_Void("Disabled"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Relays vehicle seat/exit action filter to every client");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !gEnv->bServer || !Rules()) return;
        const string& filter = GetPortString(info, FilterPort);
        if (IsPortActive(info, EnablePort))
        {
            if (stricmp(filter.c_str(), "vehicle_no_seat_change_and_exit") == 0)
                Rules()->SetVehicleLockFilter(true);
            ActivateOutput(info, OutEnabled, true);
        }
        if (IsPortActive(info, DisablePort))
        {
            if (stricmp(filter.c_str(), "vehicle_no_seat_change_and_exit") == 0)
                Rules()->SetVehicleLockFilter(false);
            ActivateOutput(info, OutDisabled, true);
        }
    }
};

// HUD:RadarControl also has a Done output used by convoy graphs. The server
// must advance those graphs even though it has no radar of its own.
class CCoopRadarControlNode : public CFlowBaseNode
{
public:
    explicit CCoopRadarControlNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopRadarControlNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("AddToRadar"), InputPortConfig_Void("RemoveFromRadar"),
            InputPortConfig_Void("AddTeamMate"), InputPortConfig_Void("RemoveTeamMate"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Updates every player's radar, including later joins");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !gEnv->bServer || !Rules() || !info->pEntity) return;
        for (int port : {1, 0, 3, 2})
            if (IsPortActive(info, port)) Rules()->Objectives().SetRadar(*Rules(), info->pEntity, port < 2 ? 1 : 2, (port % 2) == 0);
        ActivateOutput(info, 0, true);
    }
};

// HUD:RadarJammer. The jammer noise is drawn by each client's radar and PDA;
// the server keeps the level's jammer and sends it to every client, including
// later joins (Island's and Recovery's jammer, Core's alien ship).
class CCoopRadarJammerNode : public CFlowBaseNode
{
    enum { EIP_Activate, EIP_Deactivate, EIP_Radius };
    enum { EOP_Activated, EOP_Deactivated };
public:
    explicit CCoopRadarJammerNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopRadarJammerNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Activate"), InputPortConfig_Void("Deactivate"),
            InputPortConfig<float>("Radius", 1.0f), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Activated"), OutputPortConfig_Void("Deactivated"), {0} };
        config.nFlags |= EFLN_TARGET_ENTITY;
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Radar jammer on every client's HUD");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !gEnv->bServer || !Rules()) return;
        // The source node: Deactivate first, then Activate with an entity.
        if (IsPortActive(info, EIP_Deactivate))
        {
            Rules()->Radar().SetJammer(*Rules(), nullptr, 0);
            ActivateOutput(info, EOP_Deactivated, true);
        }
        if (IsPortActive(info, EIP_Activate) && info->pEntity)
        {
            Rules()->Radar().SetJammer(*Rules(), info->pEntity, GetPortFloat(info, EIP_Radius));
            ActivateOutput(info, EOP_Activated, true);
        }
    }
};

// HUD:AirstrikeControl. The strike is aimed on a client's HUD, through its
// binoculars; the server's node arms every client's HUD with the level's targets
// and reports the strike a client's HUD started (Assault's cruiser).
class CCoopAirstrikeNode : public CFlowBaseNode
{
    enum { EIP_Enable, EIP_Disable, EIP_Succeeded, EIP_Failed, EIP_Entity0 };
    enum { EOP_StartAirstrike, EOP_CancelAirstrike };
    static const int NumEntities = 8;
public:
    explicit CCoopAirstrikeNode(SActivationInfo*) {}
    ~CCoopAirstrikeNode() override { Nodes().erase(this); }
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopAirstrikeNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Enable"), InputPortConfig_Void("Disable"),
            InputPortConfig_Void("Succeeded"), InputPortConfig_Void("Failed"),
            InputPortConfig<EntityId>("EntityId_1"), InputPortConfig<EntityId>("EntityId_2"), InputPortConfig<EntityId>("EntityId_3"),
            InputPortConfig<EntityId>("EntityId_4"), InputPortConfig<EntityId>("EntityId_5"), InputPortConfig<EntityId>("EntityId_6"),
            InputPortConfig<EntityId>("EntityId_7"), InputPortConfig<EntityId>("EntityId_8"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig<EntityId>("StartAirstrike"),
            OutputPortConfig<EntityId>("CancelAirstrike"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Airstrike on every client's HUD");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (!gEnv->bServer) return;
        if (event == eFE_Initialize)
        {
            m_info = *info;
            m_targets.clear();
            Nodes().insert(this);
        }
        if (event != eFE_Activate || !Rules()) return;
        // The same order as the source node: a strike's own Disable comes before its result.
        if (IsPortActive(info, EIP_Enable))
        {
            m_targets.clear();
            string guids;
            for (int port = EIP_Entity0; port < EIP_Entity0 + NumEntities; ++port)
                if (IEntity* entity = gEnv->pEntitySystem->GetEntity(GetPortEntityId(info, port)))
                {
                    m_targets.insert(entity->GetId());
                    string guid;
                    guid.Format("%s%llx", guids.empty() ? "" : ",", entity->GetGuid());
                    guids += guid;
                }
            Rules()->SendAirstrike("Enable", guids);
        }
        if (IsPortActive(info, EIP_Disable)) { m_targets.clear(); Rules()->SendAirstrike("Disable"); }
        if (IsPortActive(info, EIP_Succeeded)) Rules()->SendAirstrike("Succeeded");
        if (IsPortActive(info, EIP_Failed)) Rules()->SendAirstrike("Failed");
    }
    static void Request(int channel, const string& guid)
    {
        IEntity* target = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(_strtoui64(guid.c_str(), nullptr, 16)));
        CActor* actor = Rules() ? Rules()->GetActorByChannelId(channel) : nullptr;
        CCoopAirstrikeNode* armed = nullptr;
        for (CCoopAirstrikeNode* node : Nodes())
            if (target && node->m_targets.count(target->GetId())) armed = node;
        const bool valid = armed && actor && actor->GetHealth() > 0;
        CryLogAlways("[CrysisCoop] AIRSTRIKE server request channel=%d target=%s valid=%d",
            channel, target ? target->GetName() : guid.c_str(), valid ? 1 : 0);
        if (!valid) return;
        // One strike per arming: the next comes only after the graph enables it again.
        armed->m_targets.clear();
        armed->ActivateOutput(&armed->m_info, EOP_StartAirstrike, target->GetId());
    }
private:
    static std::set<CCoopAirstrikeNode*>& Nodes() { static std::set<CCoopAirstrikeNode*> nodes; return nodes; }
    SActivationInfo m_info;
    std::set<EntityId> m_targets;
};

// The client half: the local HUD aims and counts down; the server's graph strikes.
class CCoopAirstrikeListener : public CHUD::IHUDListener
{
public:
    void Attach(CHUD* hud)
    {
        if (hud == m_hud) return;
        if (m_hud) m_hud->UnRegisterListener(this);
        m_hud = hud;
        if (m_hud) m_hud->RegisterListener(this);
    }
    void HUDDestroyed() override { m_hud = nullptr; }
    void OnAirstrike(int mode, EntityId entityId) override
    {
        if (mode == 1 && !gEnv->bServer && Rules()) Rules()->RequestAirstrike(entityId);
    }
private:
    CHUD* m_hud = nullptr;
};

CCoopAirstrikeListener s_airstrikeListener;

// CrysisFX:ScreenFader. The headless server has no screen to fade, and the
// original node never reports a fade there; the clients fade, the server times it.
class CCoopScreenFaderNode : public CFlowBaseNode
{
    enum { EIP_FadeGroup, EIP_FadeIn, EIP_FadeOut, EIP_UseCurColor, EIP_InTime, EIP_OutTime, EIP_Color, EIP_Texture };
    enum { EOP_FadedIn, EOP_FadedOut, EOP_CurColor };
public:
    explicit CCoopScreenFaderNode(SActivationInfo*) {}
    IFlowNodePtr Clone(SActivationInfo* info) override { return new CCoopScreenFaderNode(info); }
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] =
        {
            InputPortConfig<int>("FadeGroup", 0), InputPortConfig_Void("FadeIn"), InputPortConfig_Void("FadeOut"),
            InputPortConfig<bool>("UseCurColor", true), InputPortConfig<float>("FadeInTime", 2.0f),
            InputPortConfig<float>("FadeOutTime", 2.0f), InputPortConfig<Vec3>("color_FadeColor"),
            InputPortConfig<string>("tex_TextureName"), {0}
        };
        static const SOutputPortConfig outputs[] =
        {
            OutputPortConfig_Void("FadedIn"), OutputPortConfig_Void("FadedOut"), OutputPortConfig<Vec3>("CurColor"), {0}
        };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Fades every client's screen");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        const float now = gEnv->pTimer->GetCurrTime();
        if (event == eFE_Initialize)
        {
            m_endsAt = -1;
            info->pGraph->SetRegularlyUpdated(info->myID, false);
        }
        else if (event == eFE_Activate && Rules())
        {
            for (int port : { EIP_FadeIn, EIP_FadeOut })
            {
                if (!IsPortActive(info, port)) continue;
                const bool out = port == EIP_FadeOut;
                const float duration = GetPortFloat(info, out ? EIP_OutTime : EIP_InTime);
                Rules()->SendFade(out, duration, GetPortVec3(info, EIP_Color), GetPortBool(info, EIP_UseCurColor));
                m_out = out;
                m_endsAt = now + max(0.0f, duration);
                info->pGraph->SetRegularlyUpdated(info->myID, true);
            }
        }
        else if (event == eFE_Update && m_endsAt >= 0 && now >= m_endsAt)
        {
            m_endsAt = -1;
            info->pGraph->SetRegularlyUpdated(info->myID, false);
            ActivateOutput(info, m_out ? EOP_FadedOut : EOP_FadedIn, true);
        }
    }
private:
    float m_endsAt = -1;
    bool m_out = false;
};

// Inventory:StorePlayerInventory: every living player's inventory goes on to the next level.
class CCoopStoreInventoryNode : public CFlowBaseNode
{
public:
    explicit CCoopStoreInventoryNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), {0} };
        static const SOutputPortConfig outputs[] = { OutputPortConfig_Void("Done"), {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Stores the team's inventories for the next level");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event != eFE_Activate || !IsPortActive(info, 0) || !Rules()) return;
        Rules()->StoreTeamInventory();
        ActivateOutput(info, 0, true);
    }
};

// Mission:EndLevelNew: the server, and with it the team, goes on to the next level.
class CCoopEndLevelNode : public CFlowBaseNode
{
public:
    explicit CCoopEndLevelNode(SActivationInfo*) {}
    void GetMemoryStatistics(ICrySizer* sizer) override { sizer->Add(*this); }
    void GetConfiguration(SFlowNodeConfig& config) override
    {
        static const SInputPortConfig inputs[] = { InputPortConfig_Void("Trigger"), InputPortConfig<string>("NextLevel"), {0} };
        static const SOutputPortConfig outputs[] = { {0} };
        config.pInputPorts = inputs;
        config.pOutputPorts = outputs;
        config.sDescription = _HELP("Takes the team to the next campaign level");
        config.SetCategory(EFLN_WIP);
    }
    void ProcessEvent(EFlowEvent event, SActivationInfo* info) override
    {
        if (event == eFE_Activate && IsPortActive(info, 0) && gEnv->bServer && Rules()) Rules()->EndLevel(GetPortString(info, 1));
    }
};
}

REGISTER_FLOW_NODE("Coop:TeamStart", CCoopTeamStartNode);
REGISTER_FLOW_NODE("Coop:TeamEquip", CCoopTeamEquipNode);
REGISTER_FLOW_NODE("Coop:EnterTeamVehicle", CCoopEnterTeamVehicleNode);
REGISTER_FLOW_NODE("Coop:StartVTOL", CCoopStartVTOLNode);
REGISTER_FLOW_NODE("Coop:VTOLSphere", CCoopVTOLSphereNode);
REGISTER_FLOW_NODE("Coop:TeamPassenger", CCoopTeamPassengerNode);
REGISTER_FLOW_NODE("Coop:AIAnim", CCoopAIAnimNode);
REGISTER_FLOW_NODE("Coop:RadarControl", CCoopRadarControlNode);
REGISTER_FLOW_NODE("Coop:RadarJammer", CCoopRadarJammerNode);
REGISTER_FLOW_NODE("Coop:PlayerStaging", CCoopPlayerStagingNode);
REGISTER_FLOW_NODE("Coop:ColliderMode", CCoopColliderModeNode);
REGISTER_FLOW_NODE("Coop:ActorColliderMode", CCoopActorColliderModeNode);
REGISTER_FLOW_NODE("Coop:ActorBeam", CCoopActorBeamNode);
REGISTER_FLOW_NODE("Coop:ScreenFader", CCoopScreenFaderNode);
REGISTER_FLOW_NODE("Coop:AirstrikeControl", CCoopAirstrikeNode);
REGISTER_FLOW_NODE("Coop:HasItem", CCoopHasItemNode);
REGISTER_FLOW_NODE("Coop:TrackTransform", CCoopTrackTransformNode);
REGISTER_FLOW_NODE("Coop:RotateRelay", CCoopRotateRelayNode);
REGISTER_FLOW_NODE("Coop:Escort", CCoopEscortNode);
REGISTER_FLOW_NODE("Coop:SceneFire", CCoopSceneFireNode);
REGISTER_FLOW_NODE("Coop:AttachObject", CCoopAttachObjectNode);
REGISTER_FLOW_NODE("Coop:StoreInventory", CCoopStoreInventoryNode);
REGISTER_FLOW_NODE("Coop:EndLevel", CCoopEndLevelNode);
REGISTER_FLOW_NODE("Coop:FirstPlayer", CCoopFirstPlayerNode);
REGISTER_FLOW_NODE("Coop:ActorSensor", CCoopActorSensorNode);
REGISTER_FLOW_NODE("Coop:PlayDialog", CCoopPlayDialogNode);
REGISTER_FLOW_NODE("Coop:Dialog", CCoopDialogNode);
REGISTER_FLOW_NODE("Coop:OverlayMsg", CCoopOverlayNode);
REGISTER_FLOW_NODE("Coop:HudControl", CCoopHudControlNode);
REGISTER_FLOW_NODE("Coop:Interference", CCoopInterferenceNode);
REGISTER_FLOW_NODE("Coop:AddItem", CCoopAddItemNode);
REGISTER_FLOW_NODE("Coop:TeamItem", CCoopTeamItemNode);
REGISTER_FLOW_NODE("Coop:RemoveAllItems", CCoopRemoveAllItemsNode);
REGISTER_FLOW_NODE("Coop:EquipPack", CCoopEquipPackNode);
REGISTER_FLOW_NODE("Coop:DamageEntered", CCoopDamageEnteredNode);
REGISTER_FLOW_NODE("Coop:TeamFail", CCoopTeamFailNode);
REGISTER_FLOW_NODE("Coop:TeamInRange", CCoopTeamInRangeNode);
REGISTER_FLOW_NODE("Coop:RecycleActor", CCoopRecycleActorNode);
REGISTER_FLOW_NODE("Coop:PlayerLink", CCoopPlayerLinkNode);
REGISTER_FLOW_NODE("Coop:SuitMode", CCoopSuitModeNode);
REGISTER_FLOW_NODE("Coop:NanoSuit", CCoopNanoSuitNode);
REGISTER_FLOW_NODE("Coop:NanoSuitGet", CCoopNanoSuitGetNode);
REGISTER_FLOW_NODE("Coop:CameraShake", CCoopCameraShakeNode);
REGISTER_FLOW_NODE("Coop:ItemAnimation", CCoopItemAnimationNode);
REGISTER_FLOW_NODE("Coop:AddPickupAmmo", CCoopAddPickupAmmoNode);
REGISTER_FLOW_NODE("Coop:MusicLogic", CCoopMusicLogicNode);
REGISTER_FLOW_NODE("Coop:PlaySequence", CCoopPlaySequenceNode);
REGISTER_FLOW_NODE("Coop:BeamPlayers", CCoopBeamPlayersNode);
REGISTER_FLOW_NODE("Coop:MovePlayers", CCoopMovePlayersNode);
REGISTER_FLOW_NODE("Coop:RotatePlayers", CCoopRotatePlayersNode);
REGISTER_FLOW_NODE("Coop:EntityEvent", CCoopEntityEventNode);
REGISTER_FLOW_NODE("Coop:Checkpoint", CCoopCheckpointNode);
REGISTER_FLOW_NODE("Coop:TimeOfDay", CCoopTimeOfDayNode);
REGISTER_FLOW_NODE("Coop:MoonDirection", CCoopMoonDirectionNode);
REGISTER_FLOW_NODE("Coop:SceneEvents", CCoopSceneEventsNode);

void CoopSceneEvent(const string& sequence, bool started, bool aborted)
{
    CCoopSceneEventsNode::Notify(sequence, started, aborted);
}
REGISTER_FLOW_NODE("Coop:ClientRelay", CCoopClientRelayNode);
REGISTER_FLOW_NODE("Coop:LocalPlayer", CCoopLocalPlayerNode);

void CoopClientRelay(const string& relay, const string& value)
{
    CCoopClientRelayNode::Notify(relay, value);
}
REGISTER_FLOW_NODE("Coop:ProgressBar", CCoopProgressBarNode);
REGISTER_FLOW_NODE("Coop:Material", CCoopMaterialNode);
REGISTER_FLOW_NODE("Coop:NanoMaterial", CCoopNanoMaterialNode);
REGISTER_FLOW_NODE("Coop:MaterialParam", CCoopMaterialParamNode);
REGISTER_FLOW_NODE("Coop:TeamSeat", CCoopTeamSeatNode);
REGISTER_FLOW_NODE("Coop:ActionFilter", CCoopActionFilterNode);

void CoopAirstrikeHud(CHUD* hud)
{
    s_airstrikeListener.Attach(hud);
}

void CoopAirstrikeServer(int channel, const string& target)
{
    CCoopAirstrikeNode::Request(channel, target);
}

void CoopAirstrikeClient(CHUD* hud, const string& op, const string& targets)
{
    CryLogAlways("[CrysisCoop] AIRSTRIKE client op=%s targets=%s hud=%d", op.c_str(), targets.c_str(), hud ? 1 : 0);
    if (!hud) return;
    s_airstrikeListener.Attach(hud);
    if (op == "Enable")
    {
        hud->ClearAirstrikeEntities();
        for (size_t start = 0; start < targets.size();)
        {
            size_t end = targets.find(',', start);
            if (end == string::npos) end = targets.size();
            const string guid = targets.substr(start, end - start);
            if (EntityId id = gEnv->pEntitySystem->FindEntityByGuid(_strtoui64(guid.c_str(), nullptr, 16)))
            {
                hud->AddAirstrikeEntity(id);
                IEntity* target = gEnv->pEntitySystem->GetEntity(id);
                const Vec3 at = target ? target->GetWorldPos() : Vec3(ZERO);
                CryLogAlways("[CrysisCoop] AIRSTRIKE client target=%s class=%s pos=%.1f,%.1f,%.1f physics=%d hidden=%d",
                    target ? target->GetName() : "?", target ? target->GetClass()->GetName() : "?", at.x, at.y, at.z,
                    target && target->GetPhysics() ? 1 : 0, target && target->IsHidden() ? 1 : 0);
            }
            start = end + 1;
        }
        hud->SetAirStrikeEnabled(true);
    }
    else if (op == "Disable") hud->SetAirStrikeEnabled(false);
    else if (op == "Succeeded") hud->NotifyAirstrikeSucceeded(true);
    else if (op == "Failed") hud->NotifyAirstrikeSucceeded(false);
}
