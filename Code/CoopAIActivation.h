#pragma once
#include <map>

// Single player puts an AI actor to sleep while it is neither on screen nor near
// the local player (CGameObject's eGOAIAM_VisibleOrInRange), unless the level,
// a behavior or a graph opts it out (bAutoDisable, AI.AutoDisable, AI:AutoDisable).
// A headless server has no local player and no camera, so the server applies the
// same rule here against every living player's proximity, sightline and combat
// stimuli (gunshots, bullet passes/impacts, explosions and hits).
class CCoopAIActivation
{
public:
    CCoopAIActivation();
    ~CCoopAIActivation();

    void UpdateServer(float frameTime);

    static void WakeActor(EntityId id, float holdSeconds = 45.0f);
    static void WakeAround(const Vec3& pos, float radius, float holdSeconds = 45.0f);
    static void WakeNearRay(const Vec3& origin, const Vec3& dir, float range, float lateralRadius = 25.0f, float holdSeconds = 45.0f);
    static bool IsAsleep(EntityId id);
    static bool IsAwake(EntityId id);

private:
    void WakeNow(struct IActor* actor, float until);
    void WakeGroupNear(int groupId, const Vec3& anchor, float radius, float until);

    static CCoopAIActivation* s_instance;

    float m_timer = 0;
    unsigned m_ticks = 0;
    uint64 m_logged = 0;
    float m_logTimer = 0;
    // Actors this server has put to sleep. Anything the engine reapplies (a
    // revive, AI.AutoDisable) only ever wakes one, so the sleep is reasserted.
    std::map<EntityId, bool> m_asleep;
    // Hold-awake deadlines set by view visibility or combat stimuli.
    std::map<EntityId, float> m_wakeUntil;
};
