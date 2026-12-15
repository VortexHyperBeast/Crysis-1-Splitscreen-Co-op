#include "StdAfx.h"
#include "CoopSpawnTemplates.h"
#include "CoopGrunt.h"
#include "Game.h"
#include <IActorSystem.h>
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <ScriptHelpers.h>
#include <ICryAnimation.h>


// The original MakeSpawnable (Scripts/Utils/EntityUtils.lua) spawns a copy of a level
// template with the template's archetype, Properties and PropertiesInstance (Onslaught's
// chokepoint marines, the village roadblock guards). Only the class and name of a net
// object reach the clients, so their copy started from the class defaults: a US marine
// became the default North Korean model holding the server's SCAR. A client gives a
// net-spawned entity what the server's Lua passed, found by the template's own naming:
// SpawnedEntityName, "<template>_s" (Spawn) or the template's name (SpawnKeep).
namespace
{
    SmartScriptTable ScriptTable(IEntity* entity, const char* name)
    {
        SmartScriptTable table;
        if (IScriptTable* script = entity->GetScriptTable()) script->GetValue(name, table);
        return table;
    }

    bool SpawnsAs(IEntity* entity, const char* name)
    {
        SmartScriptTable properties = ScriptTable(entity, "Properties");
        const char* spawned = nullptr;
        // Only MakeSpawnable entities have this property.
        if (!properties.GetPtr() || !properties->GetValue("SpawnedEntityName", spawned)) return false;
        if (spawned && *spawned) return !strcmp(spawned, name);
        const char* own = entity->GetName();
        const size_t length = strlen(own);
        return !strcmp(own, name) || (!strncmp(own, name, length) && !strcmp(name + length, "_s"));
    }

    void Assign(IScriptTable* script, const char* name, IScriptTable* source)
    {
        SmartScriptTable copy(gEnv->pScriptSystem);
        copy->Clone(source, true);
        script->SetValue(name, copy);
    }

    class CSink final : public IEntitySystemSink
    {
    public:
        bool OnBeforeSpawn(SEntitySpawnParams& params) override
        {
            m_template = 0;
            // Level entities carry their GUID and tables; net objects arrive without both.
            if (gEnv->bServer || params.guid || params.pArchetype || params.pPropertiesTable || !params.pClass || !params.sName)
                return true;
            IEntityItPtr it = gEnv->pEntitySystem->GetEntityIterator();
            while (IEntity* entity = it->Next())
            {
                if (entity->GetClass() != params.pClass || !entity->GetGuid() || !SpawnsAs(entity, params.sName)) continue;
                // The archetype gives the Properties; OnSpawn copies the tables the net spawn drops.
                params.pArchetype = entity->GetArchetype();
                m_template = entity->GetId();
                CryLogAlways("[CrysisCoop] COOP spawn template name=%s template=%s archetype=%s", params.sName, entity->GetName(),
                    params.pArchetype ? params.pArchetype->GetName() : "");
                break;
            }
            return true;
        }
        // The copy's script table exists here; the net spawn has dropped any tables in its params.
        void OnSpawn(IEntity* entity, SEntitySpawnParams&) override
        {
            IEntity* source = m_template ? gEnv->pEntitySystem->GetEntity(m_template) : nullptr;
            m_template = 0;
            IScriptTable* script = entity->GetScriptTable();
            if (!source || !script) return;
            SmartScriptTable properties = ScriptTable(source, "Properties");
            SmartScriptTable instance = ScriptTable(source, "PropertiesInstance");
            if (!source->GetArchetype() && properties.GetPtr()) Assign(script, "Properties", properties);
            if (instance.GetPtr()) Assign(script, "PropertiesInstance", instance);
            // Actors pick their model (and its variation) from these tables. SetActorModel
            // reloads only a model that differs from the loaded one: a reload frees the
            // character whose attachments the actor already holds (an alien's trail
            // effect, whose next update then reads the freed attachment).
            if (entity->GetCharacter(0) && script->GetValueType("SetActorModel") == svtFunction)
                Script::CallMethod(script, "SetActorModel", false);
            if (IsCoopGrunt(entity))
                if (IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId()))
                    if (!actor->IsPlayer())
                        static_cast<CCoopGrunt*>(actor)->EnsureClientNanoSuit();
            int variation = 0;
            if (instance.GetPtr()) instance->GetValue("nVariation", variation);
            ICharacterInstance* character = entity->GetCharacter(0);
            CryLogAlways("[CrysisCoop] COOP spawn copy name=%s variation=%d model=%s", entity->GetName(), variation,
                character ? character->GetFilePath() : "");
        }
        bool OnRemove(IEntity*) override { return true; }
        void OnEvent(IEntity*, SEntityEvent&) override {}

    private:
        EntityId m_template = 0;
    };

    CSink s_sink;
    bool s_added = false;
}

void CoopSpawnTemplates::Init()
{
    if (s_added || !gEnv->pEntitySystem) return;
    gEnv->pEntitySystem->AddSink(&s_sink);
    s_added = true;
}

void CoopSpawnTemplates::Shutdown()
{
    if (!s_added || !gEnv->pEntitySystem) return;
    gEnv->pEntitySystem->RemoveSink(&s_sink);
    s_added = false;
}
