#pragma once
#include "Alien.h"
#include "Hunter.h"
#include "Scout.h"
#include "Trooper.h"
#include <IEntity.h>
#include <ISerialize.h>

class CCoopRules;

// What the aliens' scripts do on their client side in the source: an alien
// hears it was hit (OnEnemyDamage, its dodges and hiding), bleeds and cries, and
// dies in its burst. These run in Client:OnHit and Kill, which on a headless
// server either never run or play nowhere. Scripts/CoopAliens: the server sends
// the AI its damage signals and passes the presentation on to every client.
class CCoopAliens
{
public:
    // Native callbacks belong to each rules entity, unlike the persistent Lua classes.
    void Init(CCoopRules& rules);
    struct Params
    {
        EntityId entity = 0, shooter = 0, weapon = 0;
        string kind, text;
        Vec3 pos = Vec3(ZERO), dir = Vec3(ZERO);
        float value = 0;
        int part = -1, flags = 0, semantic = 0;
        // The Warrior's events ("w:" kinds, CCoopWarrior): a Warrior is not a net
        // object, so its level GUID names it, and ref carries entity ids of the
        // objects the server spawned for it.
        uint64 guid = 0;
        EntityId ref[4] = {};
        void SerializeWith(TSerialize ser);
    };
    void Update(CCoopRules& rules);
    void Receive(const Params& params);
private:
    float m_nextInstall = 0;
};

// The campaign's aliens (Aliens/Alien, Trooper, Scout, Hunter). In the source the AI's
// movement request reaches the alien on the same machine that draws it. A
// remote client has no AI, so its alien asked for no movement at all: it braked
// between physics snapshots and kept the facing it spawned with. The server
// passes on what its AI asked for, and each client's alien moves, turns and
// animates by it.
//
// The aliens' grab handler (a Scout carrying Troopers) waits for its animation's
// events to grab and drop. A headless server plays no animation: it gives those
// events at the time the source clip would, and passes the carried item and the
// grab's animation signals on to the clients, whose aliens play them.
//
// A Trooper's AI clips (melee, dodges) and jumps work the same way: the clients
// play the clip or the jump; the headless server gives itself the clip's events
// (MeleeDamage, a jump-start's Jump) and a dodge's root motion at the source's times.
// What CTrooper decides on the server only (its landing, a Scout's carry pose via
// overrideFlyAction) reaches each client's Trooper as an event or synced state.
template <class Base>
class CCoopAlienT final : public Base
{
public:
    void PrePhysicsUpdate() override;
    void Update(SEntityUpdateContext& ctx, int updateSlot) override;
    void Revive(bool fromInit = false) override;
    bool NetSerialize(TSerialize ser, EEntityAspects aspect, uint8 profile, int flags) override;
    bool CreateCodeEvent(SmartScriptTable& table) override;
    bool SetAnimationInput(const char* input, const char* value) override;
    void AnimationEvent(ICharacterInstance* character, const AnimEventInstance& event) override;
    // The server's AI asked for an animation signal (its proxy's SetAGInput).
    // For a clip that carries a melee event: the clients play it, the headless
    // server gives the alien the clip's events; returns the clip's seconds, else 0.
    float PlayAnimation(const char* value, bool signal);
    float MovementMode() const { return m_params.forceView; }
    // A Trooper's jump (CTrooper::SetParams jumpTo) runs on the server's AI only;
    // each client's Trooper gets it and jumps with its own clips and impulse.
    void SetParams(SmartScriptTable& table, bool resetFirst) override;
    void ProcessMovement(float frameTime) override;
    void ReceiveJump(const CCoopAliens::Params& params);
    // A client: the AI signal clip the server's Trooper plays (a dodge's slide).
    void ReceiveSignal(const char* value);
    // A Trooper's smart-object link (a 12 m jump, a vault): the headless server
    // carries it along the link for its clip's time, each client plays the clip
    // along the same path.
    IActorMovementController* CreateMovementController() override;
    void ReceiveNavJump(const CCoopAliens::Params& params);
private:
    using Base::m_input;
    using Base::m_viewMtx;
    using Base::m_stats;
    using Base::m_forceOrient;
    using Base::m_params;
    using Base::m_pTrailAttachment;
    using Base::m_pHealthTrailAttachment;
    using Base::m_trailSpeedScale;
    using Base::m_healthTrailScale;
    using Base::m_pGrabHandler;
    struct Request
    {
        Vec3 move = Vec3(ZERO), view = FORWARD_DIRECTION, look = Vec3(ZERO), fire = Vec3(ZERO);
        Vec3 posTarget = Vec3(ZERO), dirTarget = Vec3(ZERO), upTarget = Vec3(ZERO);
        // A Trooper: where the server's is and how fast it moves (Steer).
        Vec3 at = Vec3(ZERO), velocity = Vec3(ZERO);
        int actions = 0;
        float movementMode = 0;
        bool forceOrient = false;
        bool Differs(const Request& other) const;
    };
    void Sample();
    void Apply(float frameTime);
    void Steer();
    void FollowCarry();
    void BindTrails();
    void UpdateGrabEvents();
    void UpdateMeleeEvents();
    void UpdateJumpEvent(bool started);
    void Land(bool idle);
    void UpdateFlyAction();
    void UpdateNavJump();
    void MoveNavJump();
    void TraceSnap(float frameTime);
    // The character the alien bound its trail effects to; a client reloads it when
    // a template's archetype reaches a spawned alien, freeing those attachments.
    ICharacterInstance* m_character = nullptr;
    Request m_request, m_sent;
    Vec3 m_view = Vec3(ZERO);
    uint16 m_sequence = 0;
    float m_nextSample = 0;
    // When the server sent the last request, and when a client received it.
    float m_sentAt = 0, m_receivedAt = 0;
    // The server: where the alien was last frame, and how fast it really moved.
    Vec3 m_samplePos = Vec3(ZERO), m_moved = Vec3(ZERO);
    // The CarryItem input: the server's, and what a client's graph last got.
    int m_carry = 0, m_carryShown = 0;
    // A grab's animation events the headless server gives itself (0: none).
    float m_grabAt = 0, m_dropAt = 0;
    // The melee clip's MeleeDamage event the headless server gives itself.
    float m_meleeAt = 0;
    int m_meleeParam = 0;
    // A jump melee's JumpMeleeGround event (the leap), after the graph's lead-in.
    float m_leapAt = 0;
    // The jump-start clip's Jump event the headless server gives itself
    // (frame start time; -1: the clip has none, the source's 0.9 s fallback jumps).
    float m_jumpEventAt = 0;
    // An animation-driven clip the headless server plays without its clip: until
    // when the clip's root motion (m_slide, world velocity) carries the alien, and
    // when it ends and movement returns to physics.
    Vec3 m_slide = Vec3(ZERO);
    float m_slideUntil = 0, m_clipEnd = 0;
    // A Trooper's overrideFlyAction (a Scout carrying it: grabbedByScout), as an
    // index into the graph's Action keys: the server's, and what a client applied.
    int m_flyAction = 0, m_flyActionShown = 0;
    // The smart-object link the alien is crossing: from where to where, when it
    // started, for how long and how high its arc rises; movement stays with the
    // entity until hold.
    struct NavJump
    {
        Vec3 from = Vec3(ZERO), to = Vec3(ZERO);
        float started = 0, seconds = 0, arc = 0, hold = 0;
        bool active = false;
    };
    NavJump m_nav;
    // -coop_alienpos: where the alien was last frame, and its graph state.
    Vec3 m_tracePos = Vec3(ZERO);
    string m_traceState;
    bool m_inCodeEvent = false;
};

// The AI proxy's SetAGInput on an alien: CCoopAlienT::PlayAnimation.
float CoopAlienAnimation(IEntity* entity, const char* value, bool signal);

using CCoopAlien = CCoopAlienT<CAlien>;
using CCoopTrooper = CCoopAlienT<CTrooper>;
using CCoopScout = CCoopAlienT<CScout>;
using CCoopHunter = CCoopAlienT<CHunter>;
