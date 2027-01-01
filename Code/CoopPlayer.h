#pragma once
#include "Player.h"

// Keep remote players' server AI perception in step with their replicated suit.
class CCoopPlayer final : public CPlayer
{
public:
    bool Init(IGameObject* object) override;
    void Update(SEntityUpdateContext& context, int slot) override;
    void UpdateStats(float frameTime) override;
    void SetIntroFlightView(float pitch = -45.0f);
    void SetIntroFlightLook(const Vec3& direction);
    void SetIntroFreefall(int8 state);
    bool NetSerialize(TSerialize ser, EEntityAspects aspect, uint8 profile, int flags) override;
    // A downed player lies prone on every peer (CoopRevive.cpp), whatever its input asks.
    bool UpdateStance() override;
    // The downed fall-and-play (eAP_Sleep) and its wake-up on peers without animations.
    bool SetAspectProfile(EEntityAspects aspect, uint8 profile) override;
    // The revive stand-up seen through the head, as single player's fall-and-play shows it.
    void UpdateView(SViewParams& params) override;
    // Vehicle enter/exit, logged; a client left in a seat the server emptied gets out.
    IEntity* LinkToVehicle(EntityId vehicleId) override;
    bool PlaceBeside(IEntity* vehicle, Vec3& pos) const;
private:
    bool StandUpHeadView(Vec3& position, Quat& rotation);
    float m_standUpBlend = 0;
    Vec3 m_standUpPosition = Vec3(ZERO);
    Quat m_standUpRotation = Quat(IDENTITY);
    void ApplyNetItem();
    void UpdateItemSync(float frameTime);

    // Owner side: the last selection announced to the network.
    EntityId m_sentItem = 0;
    // Remote side: the owner's selection, kept until it could be applied.
    EntityId m_netItem = 0;
    bool m_netItemPending = false;
    bool m_netItemLogged = false;
    float m_netItemAge = 0;
    float m_netItemRetry = 0;
    bool m_syncEnabled = false;
    int8 m_introFreefall = 0;
    bool m_wasFreefall = false;
    bool m_downedStance = false;
    bool m_fallAndPlay = false;
    void StandUpWithoutAnimation();
    void UpdateFallAndPlay();
    void UpdateServerFootsteps(float frameTime);
    Vec3 m_footstepPos = Vec3(ZERO);
    float m_footstepDist = 0;
    bool m_footstepTracked = false;
    EntityId m_vehicleItem = 0;
    void UpdateVehicleSeat(float frameTime);
    float m_seatLost = 0;
    bool m_lived = false, m_died = false;   // in this level, on the owner's machine
    float m_spawnAge = 0;
    void UpdateLostItem(IInventory& inventory, bool canSelect, float frameTime);
    void UpdateNotTaken(IInventory& inventory, float frameTime);
    void TakeAnyItem();
    void UpdateBareHands(IInventory& inventory, float frameTime);
    float m_bareAge = 0;
    bool m_bareLogged = false;
    void UpdateServerHands(IInventory& inventory, float frameTime);
    float m_serverBareAge = 0;
    int m_serverBareTries = 0;
    IEntityClass* m_handsClass = nullptr;   // the last thing really in the hands
    float m_lostItemAge = 0;                // above 0: it was removed from under the player
    float m_sceneFxTimer = 0;
    bool m_wasVehicleWeaponSeat = false;
    IAIActor* m_loggedAI = nullptr;
    int m_loggedCloakState = -1;
    float m_logTimer = 0;
};
