#include "StdAfx.h"
#include "CoopSceneSounds.h"
#include "SplitScreen.h"
#include <AnimKey.h>
#include <IGameFramework.h>
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <ISound.h>
#include <ScriptHelpers.h>

namespace
{
IEntity* SoundEntity(EntityGUID guid)
{
    return gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(guid));
}

int Playing(IEntity* entity)
{
    auto* proxy = entity ? static_cast<IEntitySoundProxy*>(entity->GetProxy(ENTITY_PROXY_SOUND)) : nullptr;
    int playing = 0;
    for (uint32 i = 0; proxy; ++i)
    {
        ISound* sound = proxy->GetSoundByIndex(i);
        if (!sound) break;
        if (sound->IsPlaying() || sound->IsPlayingVirtual() || sound->IsLoading()) ++playing;
    }
    return playing;
}

void Stop(IEntity* entity, const char* scene, const char* reason)
{
    if (!entity || !entity->GetScriptTable()) return;
    const int before = Playing(entity);
    // SoundEventSpot.Event_Stop requires sender, true. Calling its Stop method
    // also clears soundid/started, so a later scene can play the entity again.
    Script::CallMethod(entity->GetScriptTable(), "Stop");
    CryLogAlways("[CrysisCoop] SCENE sound stop scene=%s entity=%s reason=%s before=%d after=%d",
        scene, entity->GetName(), reason, before, Playing(entity));
}
}

void CCoopSceneSounds::Init(IGameFramework* framework)
{
    if (!gEnv->pMovieSystem || gEnv->pSystem->IsDedicated()) return;
    framework->GetILevelSystem()->AddListener(this);
    m_initialized = true;
}

void CCoopSceneSounds::Watch(IAnimSequence* sequence)
{
    if (!m_initialized || !sequence || m_scenes.count(sequence->GetName())) return;
    auto& sounds = m_scenes[sequence->GetName()];
    for (int i = 0; i < sequence->GetNodeCount(); ++i)
    {
        IAnimNode* node = sequence->GetNode(i);
        const EntityGUID* guid = node->GetEntityGuid();
        IEntity* entity = guid ? SoundEntity(*guid) : nullptr;
        if (!entity || strcmp(entity->GetClass()->GetName(), "SoundEventSpot")) continue;
        IAnimTrack* track = node->GetTrack(APARAM_EVENT);
        if (!track) continue;
        float last = -FLT_MAX;
        bool endsStopped = false;
        for (int k = 0; k < track->GetNumKeys(); ++k)
        {
            IEventKey key;
            track->GetKey(k, &key);
            if (strcmp(key.event, "Play") && strcmp(key.event, "Stop")) continue;
            if (key.time >= last) { last = key.time; endsStopped = !strcmp(key.event, "Stop"); }
        }
        if (last == -FLT_MAX) continue;
        sounds.push_back({ *guid, endsStopped });
        m_sounds.insert(*guid);
    }
    if (!gEnv->pMovieSystem->AddMovieListener(sequence, this))
        CryLogAlways("[CrysisCoop] SCENE sound listener failed scene=%s", sequence->GetName());
}

void CCoopSceneSounds::Finish(IAnimSequence* sequence, bool interrupted)
{
    if (!sequence) return;
    const auto found = m_scenes.find(sequence->GetName());
    if (found == m_scenes.end()) return;
    for (const Sound& sound : found->second)
        // A final Play can intentionally carry into the next sequence. Its
        // Stop there, or StopAll at the end of the opening, releases it.
        if (interrupted || sound.endsStopped)
            Stop(SoundEntity(sound.guid), sequence->GetName(), interrupted ? "interrupted" : "finished");
}

void CCoopSceneSounds::OnMovieEvent(EMovieEvent event, IAnimSequence* sequence)
{
    if (event != MOVIE_EVENT_START) Finish(sequence, event == MOVIE_EVENT_ABORTED);
}

void CCoopSceneSounds::Audit(const char* reason) const
{
    int playing = 0;
    for (EntityGUID guid : m_sounds) playing += Playing(SoundEntity(guid));
    CryLogAlways("[CrysisCoop] SCENE sound audit reason=%s entities=%u active=%d", reason, unsigned(m_sounds.size()), playing);
}

void CCoopSceneSounds::StopAll(const char* reason)
{
    for (EntityGUID guid : m_sounds) Stop(SoundEntity(guid), "all", reason);
    if (!m_sounds.empty()) Audit(reason);
}

void CCoopSceneSounds::OnLoadingStart(ILevelInfo*)
{
    SplitScreen::QuietPad();   // nothing of ours runs while it loads
    StopAll("level-change");
    for (const auto& scene : m_scenes)
        if (IAnimSequence* sequence = gEnv->pMovieSystem->FindSequence(scene.first.c_str()))
            gEnv->pMovieSystem->RemoveMovieListener(sequence, this);
    m_scenes.clear();
    m_sounds.clear();
}

void CCoopSceneSounds::Shutdown(IGameFramework* framework)
{
    if (!m_initialized) return;
    OnLoadingStart(nullptr);
    framework->GetILevelSystem()->RemoveListener(this);
    m_initialized = false;
}
