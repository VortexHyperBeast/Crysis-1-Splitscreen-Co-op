#pragma once
#include <ILevelSystem.h>
#include <IMovieSystem.h>
#include <map>
#include <set>
#include <vector>

class IGameFramework;

// TrackView does not own sounds started by entity script events. Keep their
// stop events effective when a scene ends early, and release them with its level.
class CCoopSceneSounds final : public IMovieListener, public ILevelSystemListener
{
public:
    void Init(IGameFramework* framework);
    void Shutdown(IGameFramework* framework);
    void Watch(IAnimSequence* sequence);
    void Finish(IAnimSequence* sequence, bool interrupted);
    void StopAll(const char* reason);
    void Audit(const char* reason) const;
    void OnMovieEvent(EMovieEvent event, IAnimSequence* sequence) override;
    void OnLoadingStart(ILevelInfo*) override;
    void OnLoadingComplete(ILevel*) override {}
    void OnLoadingError(ILevelInfo*, const char*) override { StopAll("loading-error"); }
    void OnLevelNotFound(const char*) override { StopAll("level-not-found"); }
    void OnLoadingProgress(ILevelInfo*, int) override {}
private:
    struct Sound { EntityGUID guid; bool endsStopped; };
    std::map<string, std::vector<Sound>> m_scenes;
    std::set<EntityGUID> m_sounds;
    bool m_initialized = false;
};
