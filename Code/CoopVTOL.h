#pragma once
#include <set>

void PlaceCoopVTOL(class CCoopRules& rules, struct IVehicle& vehicle, const Vec3& position, const Quat& rotation);

// Ascension's fleet belongs to the level's rules, including late joins and revives.
class CCoopVTOL
{
public:
    void Start() { m_active = true; }
    void OnRevive(EntityId actor) { m_pending.insert(actor); }
    void SetSphere(float radius) { m_radius = radius; }
    void Update(class CCoopRules& rules);
    void Shutdown();
    bool Ready() const { return m_active && m_pending.empty(); }
    static bool IsAircraft(EntityId id);
private:
    struct Pilot
    {
        string name;
        EntityId actor = 0;
        int channel = 0;
        float readyAt = 0, frozenAt = 0, destroyedAt = 0, disconnectedAt = 0;
        bool prepared = false, used = false;
    };
    Pilot m_pilots[4];
    bool m_active = false;
    float m_radius = 0;
    float m_oldAltitude = 0;
    bool m_clientConfigured = false;
    std::set<EntityId> m_pending;
};
