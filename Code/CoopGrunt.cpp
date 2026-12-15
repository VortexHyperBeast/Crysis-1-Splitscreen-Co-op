#include "StdAfx.h"
#include "CoopMode.h"
#include "CoopGrunt.h"
#include "Item.h"
#include "PlayerMovementController.h"
#include "Game.h"
#include "CoopRules.h"
#include "CoopCombat.h"
#include "CoopAIActivation.h"
#include "CoopSleep.h"
#include <IAgent.h>
#include <IVehicleSystem.h>
#include <IScriptSystem.h>
#include <ScriptHelpers.h>
#include "CryCharAnimationParams.h"

namespace
{
// Item actions an NPC's weapon plays on its owner (CItem::PlayAction ->
// CPlayer::PlayAction): the weapon is busy and fires nothing during them.
bool IsWeaponSignal(const char* name)
{
    return !strnicmp(name, "reload", 6) || !strnicmp(name, "melee", 5) || !stricmp(name, "throw") ||
        !stricmp(name, "select") || !stricmp(name, "deselect");
}
bool ContainsNoCase(const char* text, const char* sub)
{
    if (!text || !sub || !*sub) return false;
    const size_t len = strlen(sub);
    for (const char* p = text; *p; ++p)
        if (!strnicmp(p, sub, len)) return true;
    return false;
}
// Actions in PlayerFullBody.xml that hold a non-locomotion pose (Action has
// priority 101, forceGuard=1 so clients cannot enter Walk/Run while active,
// and leaving them plays a WaitForAnimation exit clip such as fromPeekIdle,
// smokeOut, fromSit or fromSleep).
bool IsStationaryAction(const char* name)
{
    if (!name || !*name || !stricmp(name, "idle")) return false;
    static const char* const kMoving[] = {
        "climbLadderUp", "freefall", "parachute", "parachuteFallHug",
        "xCineIsland_ParaFloat", "xCineIslandParaGlide",
        "swimAboveWater", "swimUnderwater", "jumpMP", "jumpMPStrength",
        "drive", "gunnerIdle", "gunnerMounted", "enter", "exit",
        "repelHelicopter", "shipPilotSteering", "grabStruggleFP", "grabStruggleFP2"
    };
    for (const char* moving : kMoving)
        if (!stricmp(name, moving)) return false;
    return true;
}
// Full-body one-shot signals (throw, fearLeft/Right, flinch, signalMove,
// noticeBody, AIAnim, etc.) play on Layer 0 with WaitForAnimation=1. Exclude
// UpperBody-only signals (reload, select, melee, UB hand signals) and
// locomotion/jump/airborne signals so walking is never blocked during them.
bool IsMovementBlockingSignal(const char* name)
{
    if (!name || !*name || !stricmp(name, "none")) return false;
    if (!strnicmp(name, "reload", 6) || !strnicmp(name, "melee", 5) ||
        !strnicmp(name, "jump", 4) || !strnicmp(name, "suitJump", 8) ||
        !strnicmp(name, "parachute", 9) || !strnicmp(name, "xcineparachute", 14))
        return false;
    static const char* const kNonBlocking[] = {
        "select", "deselect", "first_select", "select_fist",
        "plant", "fire_detonator", "weaponAttachment",
        "signalAdvanceForward", "signalAdvanceLeft", "signalAdvanceRight",
        "signalFollow", "signalGetDown", "signalWait", "signalFireOnPosition",
        "xCineIce_PutDownMOAC_UB",
        "stuntJump", "kyongJump", "fall", "exit_ladder_top",
        "VS2_FiremanTurn", "xFiremanRunDoor", "xCineTut_S2_chair_StartWalk"
    };
    for (const char* skip : kNonBlocking)
        if (!stricmp(name, skip)) return false;
    return true;
}
// Normal Layer 0 idle or locomotion clips in PlayerFullBody.xml: once the top
// clip in Layer 0 FIFO returns to one of these, any full-body signal or action
// transition has finished and the NPC can walk without sliding.
bool IsNormalIdleOrLocomotionClip(const char* clip)
{
    if (!clip || !*clip) return true;
    return ContainsNoCase(clip, "_idle_") || ContainsNoCase(clip, "_idleKnee_") ||
        ContainsNoCase(clip, "_idleShift") || ContainsNoCase(clip, "_walk") ||
        ContainsNoCase(clip, "_run") || ContainsNoCase(clip, "_sprint") ||
        ContainsNoCase(clip, "strafe") || ContainsNoCase(clip, "_step") ||
        ContainsNoCase(clip, "rotate") || ContainsNoCase(clip, "idle2") ||
        ContainsNoCase(clip, "walk2") || ContainsNoCase(clip, "run2") ||
        ContainsNoCase(clip, "idlestep") || ContainsNoCase(clip, "swim_");
}

struct VehicleSeatInfo
{
    string agVehicle;
    int agSeat = 0;
    string enterHelper;
    string exitHelper;
    string sitHelper;
};

VehicleSeatInfo ReadVehicleSeatInfo(IVehicle* vehicle, TVehicleSeatId seatId)
{
    VehicleSeatInfo info;
    if (!vehicle) return info;
    info.agVehicle = vehicle->GetEntity()->GetClass()->GetName();
    info.agSeat = int(seatId);
    IScriptTable* vt = vehicle->GetEntity()->GetScriptTable();
    SmartScriptTable seats, seatTable;
    if (vt && vt->GetValue("Seats", seats) && seats->GetAt(int(seatId), seatTable))
    {
        const char* s = nullptr;
        if (seatTable->GetValue("agVehicleName", s) && s && *s) info.agVehicle = s;
        int n = 0;
        if (seatTable->GetValue("agSeatNumber", n) && n > 0) info.agSeat = n;
        if (seatTable->GetValue("enterHelper", s) && s && *s) info.enterHelper = s;
        if (seatTable->GetValue("exitHelper", s) && s && *s) info.exitHelper = s;
        if (seatTable->GetValue("sitHelper", s) && s && *s) info.sitHelper = s;
    }
    return info;
}

bool GetVehicleEnterTM(IVehicle* vehicle, TVehicleSeatId seatId, Matrix34& outWorldTM)
{
    if (!vehicle) return false;
    const VehicleSeatInfo info = ReadVehicleSeatInfo(vehicle, seatId);
    IVehicleHelper* helper = !info.enterHelper.empty() ? vehicle->GetHelper(info.enterHelper.c_str()) : nullptr;
    if (!helper)
        if (IVehicleSeat* seat = vehicle->GetSeatById(seatId)) helper = seat->GetSitHelper();
    if (!helper) return false;
    outWorldTM = helper->GetWorldTM();
    return true;
}

Quat HorizontalRotationFromTM(const Matrix34& tm)
{
    Vec3 dir = tm.GetColumn1();
    dir.z = 0.0f;
    if (dir.GetLengthSquared() < 0.0001f) dir = FORWARD_DIRECTION;
    else dir.Normalize();
    return Quat::CreateRotationVDir(dir);
}

bool IsVehicleEnterStateName(const char* name)
{
    if (!name || !*name) return false;
    return ContainsNoCase(name, "Enter") || ContainsNoCase(name, "toSeat") ||
        ContainsNoCase(name, "ToSeats") || ContainsNoCase(name, "toCrouch") ||
        ContainsNoCase(name, "seatToCrouch") || ContainsNoCase(name, "openHatch") ||
        ContainsNoCase(name, "closeHatch");
}

bool IsVehicleExitStateName(const char* name)
{
    if (!name || !*name) return false;
    return ContainsNoCase(name, "Exit") || ContainsNoCase(name, "fromSeat") ||
        ContainsNoCase(name, "FromPassenger") || ContainsNoCase(name, "JumpOut") ||
        ContainsNoCase(name, "repel") || ContainsNoCase(name, "EnteringVehicle") ||
        ContainsNoCase(name, "crouchGun") || ContainsNoCase(name, "gunnerIdleToCrouch") ||
        ContainsNoCase(name, "openHatch") || ContainsNoCase(name, "closeHatch");
}

bool IsVehicleSeatedStateName(const char* name)
{
    if (!name || !*name) return false;
    if (ContainsNoCase(name, "IdleNull")) return false;
    if (IsVehicleEnterStateName(name) || IsVehicleExitStateName(name)) return false;
    return ContainsNoCase(name, "passenger") || ContainsNoCase(name, "driver") ||
        ContainsNoCase(name, "gunner") || ContainsNoCase(name, "steering") ||
        ContainsNoCase(name, "Seat") || ContainsNoCase(name, "InVehicle");
}

void PlayVehicleDoorAnimation(IVehicle* vehicle, const char* animName)
{
    if (!vehicle || !animName || !*animName) return;
    if (IVehicleAnimation* va = vehicle->GetAnimation(animName))
    {
        va->StartAnimation();
        return;
    }
    auto tryChar = [&](ICharacterInstance* ch) -> bool {
        if (!ch || !ch->GetIAnimationSet() || !ch->GetISkeletonAnim()) return false;
        if (ch->GetIAnimationSet()->GetAnimIDByName(animName) < 0) return false;
        CryCharAnimationParams params;
        params.m_nLayerID = 1;
        params.m_fTransTime = 0.0f;
        params.m_nFlags = CA_FORCE_SKELETON_UPDATE;
        ch->GetISkeletonAnim()->StartAnimation(animName, 0, nullptr, nullptr, params);
        return true;
    };
    if (tryChar(vehicle->GetEntity()->GetCharacter(0))) return;
    const int parts = vehicle->GetPartCount();
    for (int i = 0; i < parts; ++i)
    {
        IVehiclePart* part = vehicle->GetPart(i);
        if (!part || !part->GetEntity()) continue;
        const int slot = part->GetSlot();
        if (slot >= 0 && tryChar(part->GetEntity()->GetCharacter(slot))) return;
    }
}

CCoopGrunt* FindCoopGrunt(EntityId id)
{
    IEntity* entity = id ? gEnv->pEntitySystem->GetEntity(id) : nullptr;
    if (!entity || !IsCoopGrunt(entity)) return nullptr;
    IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id);
    if (!actor || actor->IsPlayer()) return nullptr;
    return static_cast<CCoopGrunt*>(actor);
}

int ScriptVehicleStartEnter(IFunctionHandler* handler)
{
    ScriptHandle actorH, vehH;
    int seatId = 0;
    if (!handler->GetParam(1, actorH) || !handler->GetParam(2, vehH) || !handler->GetParam(3, seatId))
        return handler->EndFunction(false);
    CCoopGrunt* grunt = FindCoopGrunt(EntityId(actorH.n));
    return handler->EndFunction(grunt && grunt->StartServerVehicleEnter(EntityId(vehH.n), seatId));
}

int ScriptVehicleApproachFailed(IFunctionHandler* handler)
{
    ScriptHandle actorH;
    if (!handler->GetParam(1, actorH)) return handler->EndFunction(false);
    CCoopGrunt* grunt = FindCoopGrunt(EntityId(actorH.n));
    return handler->EndFunction(grunt && grunt->OnServerVehicleApproachFailed());
}

int ScriptVehicleCancel(IFunctionHandler* handler)
{
    ScriptHandle actorH;
    if (handler->GetParam(1, actorH))
        if (CCoopGrunt* grunt = FindCoopGrunt(EntityId(actorH.n)))
            grunt->CancelServerVehicleTransition();
    return handler->EndFunction();
}

int ScriptVehicleStartExit(IFunctionHandler* handler)
{
    ScriptHandle actorH, vehH;
    if (!handler->GetParam(1, actorH) || !handler->GetParam(2, vehH))
        return handler->EndFunction(false);
    CCoopGrunt* grunt = FindCoopGrunt(EntityId(actorH.n));
    return handler->EndFunction(grunt && grunt->StartServerVehicleExit(EntityId(vehH.n)));
}

int ScriptVehicleVacateSeat(IFunctionHandler* handler)
{
    ScriptHandle actorH, vehH;
    int seatId = 0;
    if (!handler->GetParam(1, actorH) || !handler->GetParam(2, vehH) || !handler->GetParam(3, seatId))
        return handler->EndFunction(false);
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    IActor* npc = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(EntityId(actorH.n));
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(EntityId(vehH.n));
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatById(TVehicleSeatId(seatId)) : nullptr;
    return handler->EndFunction(rules && rules->VacateSeatForFriendlyAI(npc, vehicle, seat));
}
float DirectionAngle(const Vec3& from, const Vec3& to);
Vec3 TurnDirection(const Vec3& from, const Vec3& to, float maxAngle);
// Multiplayer's 3600 degree/s player setting also reaches AI actors. Restore
// the single-player NPC limit before CPlayerRotation consumes the request.
class CCoopGruntMovementController final : public CPlayerMovementController
{
public:
    explicit CCoopGruntMovementController(CPlayer* player) : CPlayerMovementController(player) {}
    void Reset() override
    {
        CPlayerMovementController::Reset();
        m_aimInitialized = false;
    }
    // A living player within 100 m, where a player's camera would see the actor.
    bool NearPlayer() const
    {
        static CTimeValue sampled;
        static std::vector<Vec3> players;
        const CTimeValue now = gEnv->pTimer->GetFrameStartTime();
        if (now != sampled)
        {
            sampled = now;
            players.clear();
            IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = actors->Next())
                if (actor->IsPlayer() && actor->GetHealth() > 0) players.push_back(actor->GetEntity()->GetWorldPos());
        }
        const Vec3 pos = m_pPlayer->GetEntity()->GetWorldPos();
        for (const Vec3& player : players)
            if (player.GetSquaredDistance(pos) < 100.0f * 100.0f) return true;
        return false;
    }
    float GetRequestedPseudoSpeed() const { return m_state.HasPseudoSpeed() ? m_state.GetPseudoSpeed() : 0.0f; }
    // Degrees the server's turn-limited aim still lacks to reach the AI's aim
    // target, measured against the request itself so a fresh target counts at once.
    float AimTurnRemaining() const
    {
        if (!m_state.HasAimTarget()) return 0.0f;
        const Vec3 weapon = m_currentMovementState.weaponPosition;
        const Vec3 desired = (m_state.GetAimTarget() - weapon).GetNormalizedSafe(ZERO);
        if (desired.IsZero()) return 0.0f;
        const Vec3 aim = m_aimInitialized ? m_serverAim : m_pPlayer->GetEntity()->GetWorldRotation().GetColumn1();
        return RAD2DEG(DirectionAngle(aim, desired));
    }
    // CPlayer skips the movement controller of an idle actor that no camera
    // can see. Single player still updates the ones near the player, but a
    // headless server has no camera, so every idle actor would be skipped. A
    // vehicle crew or mounted gunner holding its aim counts as idle; its eye,
    // muzzle and aim clamp would freeze, so the AI would perceive and aim from
    // stale state and never be allowed to fire.
    bool GetStats(SStats& stats) override
    {
        const bool valid = CPlayerMovementController::GetStats(stats);
        if (gEnv->bServer && (m_pPlayer->GetLinkedVehicle() || m_pPlayer->GetActorStats()->mountedWeaponID ||
            m_action.pending || m_action.running || static_cast<CCoopGrunt*>(m_pPlayer)->HoldingMovement() ||
            static_cast<CCoopGrunt*>(m_pPlayer)->ServerVehicleTransitionActive()))
            stats.idle = false;
        // Single player never skips the actors near or visible to the player: the
        // camera sees them. Skipped, an actor keeps its last look target, so an
        // AI:AILookAt never completes (Exodus' Keegan), distant awake/alerted
        // soldiers freeze their eye/aim state, and one on its way stops for good:
        // the AI sends its move target only when it changes, speed alone does not
        // count as a move, and after 3 s the actor stands where it is.
        if (gEnv->bServer && stats.idle && (NearPlayer() || CCoopAIActivation::IsAwake(m_pPlayer->GetEntityId()) ||
            (m_state.HasMoveTarget() &&
            ((m_state.HasDesiredSpeed() && m_state.GetDesiredSpeed() > 0.001f) || (m_state.HasPseudoSpeed() && m_state.GetPseudoSpeed() > 0.001f)))))
            stats.idle = false;
        if (gEnv->bServer && stats.idle)
            if (IAIObject* ai = m_pPlayer->GetEntity()->GetAI())
                if (IUnknownProxy* proxy = ai->GetProxy())
                    if (proxy->GetAlertnessState() >= 1) stats.idle = false;
        return valid;
    }
    bool RequestMovement(CMovementRequest& request) override
    {
        if (gEnv->bServer && request.HasActorTarget() &&
            request.GetActorTarget().triggerUser != eAGTU_VehicleSystem)
        {
            // The headless server has no animations, so its graph never plays
            // the target's animation and would fail the AI's queries. The graph
            // gets throwaway queries; TickAnimatedAction completes the AI's.
            SActorTargetParams target = request.GetActorTarget();
            if (!m_action.running)
            {
                m_action.pending = true;
                m_action.animation = target.animation;
                m_action.signal = target.signalAnimation;
                m_action.navSO = target.navSO;
                m_action.queryEnd = target.pQueryEnd;
            }
            target.pQueryStart = &m_ignoredStart;
            target.pQueryEnd = &m_ignoredEnd;
            request.SetActorTarget(target);
        }
        else if (gEnv->bServer && request.RemoveActorTarget() && !m_action.running)
            m_action.pending = false;
        const bool accepted = CPlayerMovementController::RequestMovement(request);
        if (gEnv->bServer && request.HasFireTarget() && !m_pPlayer->CanFire())
            if (IItem* item = m_pPlayer->GetCurrentItem())
                if (IWeapon* weapon = item->GetIWeapon()) weapon->StopFire();
        return accepted;
    }
    bool Update(float frameTime, SActorFrameMovementParams& params) override
    {
        const bool updated = CPlayerMovementController::Update(frameTime, params);
        // The action's own movement is applied by TickAnimatedAction. While a
        // full-body animation plays on clients (the headless server has no clips
        // for WaitForAnimation or animation clamping), hold translation so the
        // NPC does not slide across the ground mid-animation.
        if (m_action.running || (gEnv->bServer && static_cast<CCoopGrunt*>(m_pPlayer)->HoldingMovement()))
        {
            params.desiredVelocity.zero();
            m_desiredSpeed = 0.0f;
            if (IAnimationGraphState* graph = m_pPlayer->GetAnimationGraphState())
                graph->SetInput(m_inputPseudoSpeed, 0.0f);
        }
        if (!updated || m_pPlayer->GetHealth() <= 0) return updated;
        // Mounted guns and vehicle seats already constrain and turn their own
        // aim. Do not feed that result through the infantry aim interpolator.
        if (m_pPlayer->GetActorStats()->mountedWeaponID || m_pPlayer->GetLinkedVehicle())
        {
            m_aimInitialized = false;
            return updated;
        }
        const float requested = RAD2DEG(fabs_tpl(params.deltaAngles.z));
        const float limit = DEG2RAD(180.0f) * frameTime;
        for (int axis = 0; axis < 3; ++axis)
            params.deltaAngles[axis] = CLAMP(params.deltaAngles[axis], -limit, limit);
        if (gEnv->bServer)
        {
            const Vec3 weapon = m_currentMovementState.weaponPosition;
            const Vec3 desired = (m_aimTarget - weapon).GetNormalizedSafe(FORWARD_DIRECTION);
            if (!m_aimInitialized)
            {
                m_serverAim = m_pPlayer->GetEntity()->GetWorldRotation().GetColumn1();
                m_aimInitialized = true;
            }
            m_serverAim = TurnDirection(m_serverAim, desired, limit);
            m_aimTarget = weapon + m_serverAim * max((m_aimTarget - weapon).GetLength(), 1.0f);
            if (params.aimIK)
            {
                params.aimTarget = m_aimTarget;
                params.lookTarget = params.aimTarget;
                m_lookTarget = params.lookTarget;
            }
        }
        if (frameTime > 0 && gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_perceptionprobe"))
            CryLogAlways("[CrysisCoop] NPC turn server=%d name=%s dt=%.5f requested=%.3f applied=%.3f",
                gEnv->bServer ? 1 : 0, m_pPlayer->GetEntity()->GetName(), frameTime,
                requested, RAD2DEG(fabs_tpl(params.deltaAngles.z)));
        return updated;
    }
    // Plays a smart object's or an AI action's animation target on the server
    // the way the graph would: the clients get the animation, a navigation
    // link carries the actor to its exit, and the AI hears that it started and
    // finished. Called every server frame; the player skips its movement
    // controller update for idle actors nobody can see.
    void TickAnimatedAction()
    {
        IAnimationGraphState* graph = m_pPlayer->GetAnimationGraphState();
        if (!graph || m_pPlayer->GetHealth() <= 0 || static_cast<SPlayerStats*>(m_pPlayer->GetActorStats())->isRagDoll)
        {
            m_action = SAnimatedAction();
            return;
        }
        IEntity* entity = m_pPlayer->GetEntity();
        const float now = gEnv->pTimer->GetCurrTime();
        if (m_action.pending && !m_action.running)
        {
            const SAnimationTarget* target = graph->GetAnimationTarget();
            if (!target || !target->activated) return;
            StartAnimatedAction(graph, entity, now);
        }
        if (!m_action.running) return;
        const float elapsed = now - m_action.started;
        if (m_action.navSO)
        {
            // A ballistic arc to the exit; the clip itself only plays on clients.
            const float t = min(1.0f, elapsed / m_action.landing);
            Vec3 position = Vec3::CreateLerp(m_action.from, m_action.to, t);
            position.z += sin_tpl(t * gf_PI) * m_action.arc;
            Matrix34 tm = entity->GetWorldTM();
            tm.SetTranslation(position);
            entity->SetWorldTM(tm);
        }
        if (m_action.held)
        {
            if (elapsed < 0.15f || static_cast<CCoopGrunt*>(m_pPlayer)->HoldingMovement()) return;
        }
        else if (elapsed < m_action.duration) return;
        m_action.running = false;
        graph->ClearTrigger(eAGTU_AI);
        // A one-shot signal ends with its clip; the server's own change of the
        // input answers the AI's end query without the clients replaying it.
        if (m_action.signal)
        {
            static_cast<CCoopGrunt*>(m_pPlayer)->IgnoreSignal(m_action.animation.c_str());
            AnswerQuery(graph, "Signal", "none", m_action.queryEnd);
        }
        // The path the AI planned before the link still starts at its entry;
        // following it would send the actor back up for the same link.
        if (m_action.navSO)
        {
            // The link's animation normally returns movement to physics when
            // it leaves its state. The headless graph has no clip to leave;
            // animation-controlled height would keep the actor at the exit's
            // altitude even as it walks down a hill (Exodus' Prophet).
            if (IAnimatedCharacter* character = m_pPlayer->GetAnimatedCharacter())
            {
                character->SetMovementControlMethods(eMCM_Entity, eMCM_Entity);
                if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] NPC animated action physics restored name=%s", entity->GetName());
            }
            if (IPipeUser* pipe = CastToIPipeUserSafe(entity->GetAI()))
                pipe->ClearPath("CrysisCoop smart object link done");
        }
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] NPC animated action end name=%s animation=%s pos=%.2f,%.2f,%.2f",
            entity->GetName(), m_action.animation.c_str(), entity->GetWorldPos().x, entity->GetWorldPos().y, entity->GetWorldPos().z);
    }
private:
    struct SAnimatedAction
    {
        bool pending = false;
        bool running = false;
        bool navSO = false;
        bool signal = true;
        bool held = false;
        string animation;
        TAnimationGraphQueryID* queryEnd = nullptr;
        float started = 0;
        float duration = 0;
        float landing = 0;
        float arc = 0;
        Vec3 from = ZERO;
        Vec3 to = ZERO;
    };

    // The graph answers a query only when the input it is attached to takes a
    // new value, so a value it already has is first moved off its fallback.
    void AnswerQuery(IAnimationGraphState* graph, const char* name, const char* fallback, TAnimationGraphQueryID* query)
    {
        if (!query) return;
        const IAnimationGraphState::InputID input = graph->GetInputId(name);
        const string value = m_action.animation;
        char current[256] = {};
        graph->GetInput(input, current);
        if (value == current) graph->SetInput(input, fallback);
        graph->SetInput(input, value.c_str(), query);
    }

    void StartAnimatedAction(IAnimationGraphState* graph, IEntity* entity, float now)
    {
        m_action.pending = false;
        m_action.running = true;
        m_action.started = now;
        m_action.from = entity->GetWorldPos();
        m_action.to = m_action.from;
        if (m_action.navSO)
            if (IPipeUser* pipe = CastToIPipeUserSafe(entity->GetAI()))
                m_action.to = pipe->GetLastSOExitHelperPos();
        // Without the clip, time the action by its run-up, fall and recovery.
        const float drop = max(0.0f, m_action.from.z - m_action.to.z);
        const float climb = max(0.0f, m_action.to.z - m_action.from.z);
        const float across = Vec2(m_action.to - m_action.from).GetLength();
        m_action.landing = 0.6f + sqrt_tpl(2.0f * drop / 9.81f) + climb * 0.35f + across * 0.15f;
        m_action.arc = min(1.5f, 0.3f + climb + 0.1f * (drop + across));
        m_action.duration = m_action.navSO ? m_action.landing + 0.4f + min(drop, 8.0f) * 0.15f : 1.5f;
        CCoopGrunt* grunt = static_cast<CCoopGrunt*>(m_pPlayer);
        grunt->ReplicateAnimation(m_action.animation.c_str(), m_action.signal, !m_action.navSO, 5.0f);
        m_action.held = !m_action.navSO && m_action.signal && grunt->HoldingMovement();
        // The AI already hears the start from the trigger. A looping action
        // stays on the graph until the AI changes it, so it is done at once.
        if (!m_action.signal)
        {
            if (m_action.queryEnd) AnswerQuery(graph, "Action", "idle", m_action.queryEnd);
            else graph->SetInput(graph->GetInputId("Action"), m_action.animation.c_str());
            m_action.duration = 0;
        }
        const Vec3 facing = entity->GetWorldRotation().GetColumn1();
        const SAnimationTarget* target = graph->GetAnimationTarget();
        const Vec3 targetFacing = target ? target->orientation.GetColumn1() : facing;
        const Vec3 targetPos = target ? target->position : m_action.from;
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] NPC animated action start name=%s animation=%s signal=%d navSO=%d from=%.2f,%.2f,%.2f to=%.2f,%.2f,%.2f duration=%.2f yaw=%.1f target=%.2f,%.2f,%.2f targetYaw=%.1f",
            entity->GetName(), m_action.animation.c_str(), m_action.signal ? 1 : 0, m_action.navSO ? 1 : 0,
            m_action.from.x, m_action.from.y, m_action.from.z, m_action.to.x, m_action.to.y, m_action.to.z, m_action.duration,
            RAD2DEG(atan2_tpl(-facing.x, facing.y)), targetPos.x, targetPos.y, targetPos.z, RAD2DEG(atan2_tpl(-targetFacing.x, targetFacing.y)));
    }

    SAnimatedAction m_action;
    TAnimationGraphQueryID m_ignoredStart = 0;
    TAnimationGraphQueryID m_ignoredEnd = 0;
    Vec3 m_serverAim = FORWARD_DIRECTION;
    bool m_aimInitialized = false;
};

float DirectionAngle(const Vec3& from, const Vec3& to)
{
    return atan2_tpl(from.Cross(to).GetLength(), CLAMP(from.Dot(to), -1.0f, 1.0f));
}

Vec3 TurnDirection(const Vec3& from, const Vec3& to, float maxAngle)
{
    const float angle = DirectionAngle(from, to);
    if (angle <= maxAngle || angle < 0.0001f) return to;
    // Rotation about a stable axis also handles exactly opposite directions.
    Vec3 axis = from.Cross(to);
    if (axis.GetLengthSquared() < 0.000001f) axis = from.GetOrthogonal();
    return (Quat::CreateRotationAA(maxAngle, axis.GetNormalized()) * from).GetNormalizedSafe(to);
}
}

IActorMovementController* CCoopGrunt::CreateMovementController()
{
    return m_syncEnabled ? new CCoopGruntMovementController(this) : CPlayer::CreateMovementController();
}

bool CCoopGrunt::CanFire()
{
    if (!CPlayer::CanFire()) return false;
    if (!m_syncEnabled || !gEnv->bServer) return true;
    // The mounted controller substitutes the muzzle position after calculating
    // fireDirection; comparing it with the soldier's aim can reject a legal
    // shot. Native AI already checks the turret limits through isAiming.
    if (GetActorStats()->mountedWeaponID || GetLinkedVehicle()) return true;
    // Single-player AI can always fire; the server only waits while its
    // turn-limited aim is still swinging to a new target, so it does not fire
    // sideways. The fire point itself may lie off the aim (deliberate misses,
    // point-blank weapon offset); comparing against it held such soldiers'
    // fire for good, and they stood aiming without ever shooting.
    const float error = static_cast<CCoopGruntMovementController*>(GetMovementController())->AimTurnRemaining();
    const bool aligned = error <= 10.0f;
    if (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_perceptionprobe"))
        CryLogAlways("[CrysisCoop] NPC fire name=%s aimError=%.3f allowed=%d", GetEntity()->GetName(), error, aligned ? 1 : 0);
    return aligned;
}

void CCoopGrunt::RagDollize(bool fallAndPlay)
{
    if (m_syncEnabled && !fallAndPlay)
    {
        if (gEnv->bServer && m_srvVehPhase != SrvVehPhase::None) CancelServerVehicleTransition();
        if (!gEnv->bServer)
        {
            if (m_cliVehMode != 0) ClearClientVehicleTransition(false);
            m_cliLastSeatVeh = 0;
        }
    }
    // KillPlayer selects the ragdoll profile before Kill notifies the seat.
    // CActor refuses to ragdoll a linked passenger; the headless seat cannot
    // play the death animation that would unlink it later. Complete that
    // native seat cleanup before physicalizing, also on remote clients.
    if (m_syncEnabled && !fallAndPlay)
        if (IVehicle* vehicle = GetLinkedVehicle())
            if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(GetEntityId()))
                seat->UnlinkPassenger(true);
    if (m_syncEnabled && !gEnv->bServer && !fallAndPlay && !m_stats.isRagDoll)
    {
        // A late join may receive the dead physics profile before UpdateStats
        // has sampled gravity. CPlayer copies that value into the ragdoll.
        const Vec3 previous = m_stats.gravity;
        pe_params_buoyancy buoyancy;
        gEnv->pPhysicalWorld->CheckAreas(GetEntity()->GetWorldPos(), m_stats.gravity, &buoyancy);
        m_wakeCorpse = previous.GetLengthSquared() < 0.01f && m_stats.gravity.GetLengthSquared() > 1;
        CryLogAlways("[CrysisCoop] NPC ragdoll gravity name=%s previous=%.3f,%.3f,%.3f world=%.3f,%.3f,%.3f",
            GetEntity()->GetName(), previous.x, previous.y, previous.z,
            m_stats.gravity.x, m_stats.gravity.y, m_stats.gravity.z);
    }
    CPlayer::RagDollize(fallAndPlay);
}

bool CCoopGrunt::SetAspectProfile(EEntityAspects aspect, uint8 profile)
{
    const bool result = CPlayer::SetAspectProfile(aspect, profile);
    if (aspect == eEA_Physics && CoopSleep::WokeWithoutStandUp(GetEntityId())) m_stats.isStandingUp = false;
    return result;
}

CCoopGrunt::CCoopGrunt()
{
    m_input.stance = STANCE_STAND;
    m_stance = STANCE_STAND;
    m_desiredStance = STANCE_STAND;
    m_watch.owner = this;
    m_vehWatch.owner = this;
}

CCoopGrunt::~CCoopGrunt()
{
    if (m_watch.graph) m_watch.graph->RemoveListener(&m_watch);
    if (m_vehWatch.graph) m_vehWatch.graph->RemoveListener(&m_vehWatch);
}

void CCoopGrunt::SignalWatch::QueryComplete(TAnimationGraphQueryID id, bool succeeded)
{
    if (!query || id != query) return;
    if (!entered && succeeded && graph)
    {
        entered = true;
        graph->QueryLeaveState(&query);
        return;
    }
    query = 0;
    if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] NPC anim signal finished name=%s count=%d played=%d", owner->GetEntity()->GetName(), count, entered ? 1 : 0);
    if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules())) rules->SendAnimationDone(owner->GetEntityId(), count);
}

bool CCoopGrunt::Init(IGameObject* object)
{
    const ICmdLine* command = gEnv->pSystem->GetICmdLine();
    const ICmdLineArg* probe = command->FindArg(eCLAT_Pre, "coop_aiprobe");
    const bool coopAi = CoopMode::Ai();
    m_syncEnabled = ((probe && probe->GetIValue() >= 0 && probe->GetIValue() <= 2) || coopAi) &&
        !command->FindArg(eCLAT_Pre, "coop_netprobe");
    m_input.stance = STANCE_STAND;
    m_stance = STANCE_STAND;
    m_desiredStance = STANCE_STAND;
    if (!CPlayer::Init(object))
        return false;
    if (m_syncEnabled && !gEnv->bServer)
    {
        m_stats.inZeroG = false;
        m_stats.relativeWaterLevel = 100.0f;
        m_stats.relativeBottomDepth = 0.0f;
        m_stats.inWaterTimer = -100.0f;
        m_stance = STANCE_STAND;
        m_desiredStance = STANCE_STAND;
        if (m_pAnimatedCharacter)
        {
            m_pAnimatedCharacter->SetParams(m_pAnimatedCharacter->GetParams().ModifyFlags(eACF_ImmediateStance, 0));
            m_pAnimatedCharacter->RequestStance(STANCE_STAND, "combat");
        }
        if (IAnimationGraphState* pGraph = GetAnimationGraphState())
        {
            pGraph->SetInput(pGraph->GetInputId("Stance"), "combat");
        }
        if (ICharacterInstance* character = GetEntity()->GetCharacter(0))
        {
            if (ISkeletonPose* pose = character->GetISkeletonPose())
            {
                pose->SetAimIKFadeOut(0);
                pose->SetForceSkeletonUpdate(4);
            }
        }
        UpdateClientAnimation();
    }
    return true;
}

void CCoopGrunt::PostInit(IGameObject* object)
{
    CPlayer::PostInit(object);
    if (!gEnv->bServer)
        EnsureClientNanoSuit();
    if (m_syncEnabled && !gEnv->bServer)
    {
        m_stats.inZeroG = false;
        m_stats.relativeWaterLevel = 100.0f;
        m_stats.relativeBottomDepth = 0.0f;
        m_stats.inWaterTimer = -100.0f;
        m_stance = STANCE_STAND;
        m_desiredStance = STANCE_STAND;
        if (m_pAnimatedCharacter)
        {
            m_pAnimatedCharacter->SetParams(m_pAnimatedCharacter->GetParams().ModifyFlags(eACF_ImmediateStance, 0));
            m_pAnimatedCharacter->RequestStance(STANCE_STAND, "combat");
        }
        if (IAnimationGraphState* pGraph = GetAnimationGraphState())
        {
            pGraph->SetInput(pGraph->GetInputId("Stance"), "combat");
        }
    }
}

void CCoopGrunt::ResetAnimGraph()
{
    CPlayer::ResetAnimGraph();
    if (m_syncEnabled && !gEnv->bServer)
    {
        m_stats.inZeroG = false;
        m_stats.relativeWaterLevel = 100.0f;
        m_stats.relativeBottomDepth = 0.0f;
        m_stats.inWaterTimer = -100.0f;
        m_stance = STANCE_STAND;
        m_desiredStance = STANCE_STAND;
        if (m_pAnimatedCharacter)
        {
            m_pAnimatedCharacter->SetParams(m_pAnimatedCharacter->GetParams().ModifyFlags(eACF_ImmediateStance, 0));
            m_pAnimatedCharacter->RequestStance(STANCE_STAND, "combat");
        }
        if (IAnimationGraphState* pGraph = GetAnimationGraphState())
        {
            pGraph->SetInput(pGraph->GetInputId("Stance"), "combat");
        }
    }
}

void CCoopGrunt::PrePhysicsUpdate()
{
    if (m_syncEnabled && gEnv->bServer)
    {
        SampleAnimationInputs();
        SampleNanoSuit();
    }
    if (m_syncEnabled && !gEnv->bServer)
    {
        m_stats.inZeroG = false;
        m_stats.relativeWaterLevel = 100.0f;
        m_stats.relativeBottomDepth = 0.0f;
        m_stats.inWaterTimer = -100.0f;
    }
    CPlayer::PrePhysicsUpdate();
    if (m_syncEnabled && gEnv->bServer)
    {
        SampleAnimationInputs();
        SampleNanoSuit();
    }
    if (m_syncEnabled && !gEnv->bServer)
    {
        m_stats.inZeroG = false;
        if (m_stance == STANCE_ZEROG || m_stance == STANCE_SWIM || m_stance == STANCE_NULL)
        {
            m_stance = (m_input.stance >= STANCE_STAND && m_input.stance < STANCE_LAST &&
                        m_input.stance != STANCE_ZEROG && m_input.stance != STANCE_SWIM)
                ? static_cast<EStance>(m_input.stance)
                : STANCE_STAND;
            m_desiredStance = m_stance;
        }
    }
}

void CCoopGrunt::Update(SEntityUpdateContext& context, int slot)
{
    if (m_syncEnabled && !gEnv->bServer)
    {
        UpdateClientAnimation();
        m_stats.inZeroG = false;
        m_stats.relativeWaterLevel = 100.0f;
        m_stats.relativeBottomDepth = 0.0f;
        m_stats.inWaterTimer = -100.0f;
        if (IAnimationGraphState* graph = GetAnimationGraphState())
        {
            char currentStance[256] = {};
            const int stanceId = graph->GetInputId("Stance");
            graph->GetInput(stanceId, currentStance);
            if (strcmp(currentStance, "zerog") == 0 || strcmp(currentStance, "swim") == 0 || currentStance[0] == '\0')
            {
                const char* targetStance = (m_input.stance == STANCE_RELAXED) ? "relaxed" : "combat";
                graph->SetInput(stanceId, targetStance);
                if (m_pAnimatedCharacter)
                    m_pAnimatedCharacter->RequestStance((m_input.stance == STANCE_RELAXED) ? STANCE_RELAXED : STANCE_STAND, targetStance);
            }
        }
    }
    CPlayer::Update(context, slot);
    if (m_syncEnabled && !m_colliderApplied) ApplyColliderMode();
    if (m_syncEnabled && gEnv->bServer)
    {
        UpdateServerVehicleTransition();
        static_cast<CCoopGruntMovementController*>(GetMovementController())->TickAnimatedAction();
        SampleAnimationInputs();
        SampleNanoSuit();
    }
    if (m_syncEnabled && !gEnv->bServer)
    {
        ApplyClientNanoSuit();
        UpdateClientVehicleTransition();
        if (m_cliVehMode == 0)
        {
            ApplyAnimationInputs();
            UpdateClientMoveHold();
        }
    }
    if (m_syncEnabled && !gEnv->bServer && m_watch.query &&
        (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_clipprobe") || gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_spherecampaign")))
    {
        const float now = gEnv->pTimer->GetCurrTime();
        if (now >= m_nextClipLog)
        {
            m_nextClipLog = now + 0.5f;
            IEntity* entity = GetEntity();
            const Vec3 pos = entity->GetWorldPos();
            const Vec3 fwd = entity->GetWorldRotation().GetColumn1();
            Vec3 anim = pos, root = pos;
            float animYaw = 0;
            if (m_pAnimatedCharacter)
            {
                const QuatT& location = m_pAnimatedCharacter->GetAnimLocation();
                anim = location.t;
                const Vec3 dir = location.q.GetColumn1();
                animYaw = RAD2DEG(atan2_tpl(-dir.x, dir.y));
            }
            if (ICharacterInstance* character = entity->GetCharacter(0))
                if (ISkeletonPose* pose = character->GetISkeletonPose())
                    root = entity->GetSlotWorldTM(0) * pose->GetAbsJointByID(0).t;
            IAnimationGraphState* graph = GetAnimationGraphState();
            CryLogAlways("[CrysisCoop] NPC clip name=%s signal=%s state=%s pos=%.2f,%.2f,%.2f yaw=%.1f anim=%.2f,%.2f,%.2f animYaw=%.1f root=%.2f,%.2f,%.2f",
                entity->GetName(), m_signal.c_str(), graph ? graph->GetCurrentStateName() : "", pos.x, pos.y, pos.z,
                RAD2DEG(atan2_tpl(-fwd.x, fwd.y)), anim.x, anim.y, anim.z, animYaw, root.x, root.y, root.z);
        }
    }
    if (m_wakeCorpse && GetHealth() <= 0 && GetEntity()->GetPhysics() &&
        GetEntity()->GetPhysics()->GetType() == PE_ARTICULATED)
    {
        pe_status_awake status;
        const int wasAwake = GetEntity()->GetPhysics()->GetStatus(&status);
        pe_action_awake awake;
        awake.bAwake = 1;
        GetEntity()->GetPhysics()->Action(&awake);
        m_wakeCorpse = false;
        CryLogAlways("[CrysisCoop] NPC late corpse wake name=%s wasAwake=%d", GetEntity()->GetName(), wasAwake);
    }
    if (!m_syncEnabled || GetHealth() <= 0) return;
    if (gEnv->bServer) UpdateTargetPriorities(gEnv->pTimer->GetFrameStartTime().GetSeconds());
    // A vehicle crew has no physics of its own, so the pre-physics request that
    // carries the server's aim never runs for it. Aim the seat directly: its
    // turret then turns the way the server's crew looks, as on the server.
    // Drivers count too: tank, helicopter, VTOL and AAA drivers own the main
    // gun and its turret.
    if (!gEnv->bServer && m_sequence)
        if (IVehicle* vehicle = GetLinkedVehicle())
        {
            IVehicleSeat* seat = vehicle->GetSeatForPassenger(GetEntityId());
            IMovementController* controller = vehicle->GetPassengerMovementController(GetEntityId());
            if (seat && controller)
            {
                SMovementState state;
                controller->GetMovementState(state);
                CMovementRequest request;
                const Vec3 target = state.weaponPosition + m_aimDirection * 50.0f;
                request.SetAimTarget(target);
                request.SetLookTarget(target);
                controller->RequestMovement(request);
            }
        }
    if (!gEnv->bServer)
        if (CItem* item = static_cast<CItem*>(GetCurrentItem()))
            if (!item->IsMounted() && item->GetOwnerId() == GetEntityId() && item->IsSelected() &&
                (item->GetEntity()->IsHidden() || !(item->GetStats().viewmode & CItem::eIVM_ThirdPerson)))
            {
                // Pickup replication can hide an already selected item after the
                // current-item aspect; selecting the same ID does not restore it.
                // Mounted weapons use their first-person geometry for everyone.
                item->Hide(false);
                item->OnEnterThirdPerson();
                CryLogAlways("[CrysisCoop] NPC weapon restored name=%s id=%u", GetEntity()->GetName(), item->GetEntityId());
            }
    const float now = gEnv->pTimer->GetFrameStartTime().GetSeconds();
    if (now < m_nextSnapshot) return;
    m_nextSnapshot = now + 0.1f;
    const bool logSnapshot = !CoopMode::QuietLog();
    // Remote clients need this block only for diagnostics. The server still
    // samples movement at 10 Hz regardless of logging.
    if (!gEnv->bServer && !logSnapshot) return;
    SMovementState state;
    GetMovementController()->GetMovementState(state);
    CItem* snapshotItem = logSnapshot ? static_cast<CItem*>(GetCurrentItem()) : nullptr;
    if (CItem* item = snapshotItem)
    {
        ICharacterInstance* character = GetEntity()->GetCharacter(0);
        IAttachment* hand = character ? character->GetIAttachmentManager()->GetInterfaceByName(
            item->GetParams().attachment[item->GetStats().hand].c_str()) : nullptr;
        IAttachmentObject* binding = hand ? hand->GetIAttachmentObject() : nullptr;
        const EntityId attached = binding && binding->GetAttachmentType() == IAttachmentObject::eAttachment_Entity
            ? static_cast<CEntityAttachment*>(binding)->GetEntityId() : 0;
        const Vec3 position = item->GetEntity()->GetWorldPos();
        const Vec3 handPosition = hand ? hand->GetAttWorldAbsolute().t : ZERO;
        CryLogAlways("[CrysisCoop] NPC weapon server=%d t=%.3f name=%s id=%u owner=%u selected=%d hidden=%d view=%d fp=%d hand=%d attached=%u drawn=%d geometry=%d handHidden=%d distance=%.3f x=%.3f y=%.3f z=%.3f firing=%.3f",
            gEnv->bServer ? 1 : 0, now, GetEntity()->GetName(), item->GetEntityId(), item->GetOwnerId(),
            item->GetStats().selected ? 1 : 0, item->GetEntity()->IsHidden() ? 1 : 0,
            item->GetStats().viewmode, item->GetStats().fp ? 1 : 0, hand ? 1 : 0, attached,
            (item->GetEntity()->GetSlotFlags(CItem::eIGS_ThirdPerson) & ENTITY_SLOT_RENDER) ? 1 : 0,
            item->GetEntity()->GetStatObj(CItem::eIGS_ThirdPerson) ? 1 : 0,
            hand ? hand->IsAttachmentHidden() : -1, (position - handPosition).GetLength(), position.x, position.y, position.z, GetActorStats()->inFiring);
    }
    if (IAnimationGraphState* graph = logSnapshot ? GetAnimationGraphState() : nullptr)
    {
        char item[256] = {}, action[256] = {}, aiming[256] = {}, stance[256] = {};
        graph->GetInput(graph->GetInputId("Item"), item);
        graph->GetInput(graph->GetInputId("Action"), action);
        graph->GetInput(graph->GetInputId("Aiming"), aiming);
        graph->GetInput(graph->GetInputId("Stance"), stance);
        ICharacterInstance* character = GetEntity()->GetCharacter(0);
        const char* clip = "none";
        float phase = 0.0f, playback = 0.0f;
        if (character && character->GetISkeletonAnim()->GetNumAnimsInFIFO(0))
        {
            CAnimation& animation = character->GetISkeletonAnim()->GetAnimFromFIFO(0, 0);
            clip = character->GetIAnimationSet()->GetNameByAnimID(animation.m_LMG0.m_nAnimID[0]);
            phase = animation.m_fAnimTime;
            playback = animation.m_fCurrentPlaybackSpeed;
        }
        CryLogAlways("[CrysisCoop] NPC pose server=%d t=%.3f name=%s item=%s action=%s aiming=%s aimRequest=%d aimBlend=%.3f firing=%.3f stance=%s graph=%s clip=%s ikStatus=%u ikAllowed=%d pseudo=%.3f phase=%.3f playback=%.3f velocity=%.3f desired=%.3f sent=%.3f",
            gEnv->bServer ? 1 : 0, now, GetEntity()->GetName(), item, action, aiming, m_aimRequested ? 1 : 0,
            character ? character->GetISkeletonPose()->GetAimIKBlend() : -1.0f, GetActorStats()->inFiring,
            stance, graph->GetCurrentStateName(), clip,
            character ? character->GetISkeletonPose()->GetAimIKStatus() : 0, GetAnimatedCharacter()->IsLookIkAllowed() ? 1 : 0,
            graph->GetInputAsFloat(graph->GetInputId("PseudoSpeed")), phase, playback,
            GetActorStats()->velocity.GetLength(), state.desiredSpeed, m_pseudoSpeed);
    }
    if (!gEnv->bServer)
        return;
    // A vehicle crew has no stance, but its aim still turns the seat's weapon.
    const bool validStance = state.stance >= STANCE_STAND && state.stance < STANCE_LAST;
    if (!validStance && !GetLinkedVehicle()) return;
    const bool holding = HoldingMovement();
    if (validStance)
    {
        m_input.stance = static_cast<uint8>(state.stance);
        const float maxSpeed = GetStanceMaxSpeed(state.stance);
        m_input.deltaMovement = holding ? ZERO : (state.movementDirection.GetNormalizedSafe(ZERO) *
            (maxSpeed > 0.001f ? CLAMP(state.desiredSpeed / maxSpeed, 0.0f, 1.0f) : 0.0f));
    }
    m_input.lookDirection = state.eyeDirection.GetNormalizedSafe(FORWARD_DIRECTION);
    m_input.leanl = state.lean < -0.01f;
    m_input.leanr = state.lean > 0.01f;
    m_aimDirection = state.aimDirection.GetNormalizedSafe(FORWARD_DIRECTION);
    m_bodyDirection = state.bodyDirection.GetNormalizedSafe(FORWARD_DIRECTION);
    // The graph input carries the controller's minimum for animation targets;
    // the request carries sprint urgency above run.
    m_pseudoSpeed = holding ? 0.0f : max(GetAnimationGraphState()->GetInputAsFloat(GetAnimationGraphState()->GetInputId("PseudoSpeed")),
        static_cast<CCoopGruntMovementController*>(GetMovementController())->GetRequestedPseudoSpeed());
    m_serverAim = m_aimRequested;
    // Match startup can recreate actors; keep diagnostic sequence IDs distinct.
    static uint16 nextSequence = 0;
    m_sequence = ++nextSequence;
    GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
}

// BasicAI:OnReset sets the archetype's collider (eiColliderMode: Reckoning's carrier
// crew are non-pushable) on the server only; a client's copy stayed pushable, so a
// player walked them off their posts. Every peer applies it.
void CCoopGrunt::ApplyColliderMode()
{
    if (!m_pAnimatedCharacter) return;
    m_colliderApplied = true;
    SmartScriptTable properties;
    int mode = 0;
    IScriptTable* script = GetEntity()->GetScriptTable();
    if (!script || !script->GetValue("Properties", properties) || !properties->GetValue("eiColliderMode", mode)) return;
    if (mode <= eColliderMode_Undefined || mode >= eColliderMode_COUNT) return;
    m_pAnimatedCharacter->RequestPhysicalColliderMode(EColliderMode(mode), eColliderModeLayer_Script, "CoopProperties");
}

void CCoopGrunt::UpdateClientAnimation()
{
    ICharacterInstance* character = GetEntity()->GetCharacter(0);
    if (!character) return;
    // Keep nearby/visible soldiers fully posed. Distant offscreen soldiers
    // use the engine's normal animation culling instead of forcing every
    // skeleton on the entire map. One-shot graph queries must still finish
    // offscreen, since the server waits for their completion.
    const bool force = GetHealth() > 0 && (m_watch.query || m_activeMoveHoldSeq >= 0 || m_cliVehMode != 0 ||
        (!GetEntity()->IsHidden() && (GetGameObject()->IsProbablyVisible() || !GetGameObject()->IsProbablyDistant())));
    const int flags = character->GetFlags();
    const int wanted = force ? flags | CS_FLAG_UPDATE_ALWAYS : flags & ~CS_FLAG_UPDATE_ALWAYS;
    if (wanted != flags) character->SetFlags(wanted);
    const float now = gEnv->pTimer->GetFrameStartTime().GetSeconds();
    if (force && (wanted != flags || now >= m_nextSkeletonUpdate))
    {
        if (ISkeletonPose* pose = character->GetISkeletonPose()) pose->SetForceSkeletonUpdate(4);
        m_nextSkeletonUpdate = now + 0.1f;
    }
}

void CCoopGrunt::UpdateTargetPriorities(float now)
{
    IAIObject* object = GetEntity()->GetAI();
    IPuppet* puppet = object ? object->CastToIPuppet() : nullptr;
    IAIActor* ai = object ? object->CastToIAIActor() : nullptr;
    IPipeUser* pipe = object ? object->CastToIPipeUser() : nullptr;
    if (object != m_priorityAI)
    {
        m_preferredTarget = 0;
        m_nextTargetEvaluation = 0;
        m_priorityAI = object;
    }
    if (!puppet || !ai || !pipe || !ai->IsActive() || now < m_nextTargetEvaluation) return;
    m_nextTargetEvaluation = now + 0.5f;
    auto* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
    SMovementState state;
    GetMovementController()->GetMovementState(state);
    struct Candidate { IActor* actor; float distance; int pressure; float score; };
    std::vector<Candidate> candidates;
    IActorIteratorPtr players = actors->CreateActorIterator();
    while (IActor* player = players->Next())
    {
        if (!player->IsPlayer() || player->GetHealth() <= 0) continue;
        IAIObject* target = player->GetEntity()->GetAI();
        if (!target || !target->IsEnabled() ||
            static_cast<CPlayer*>(player)->GetSpectatorMode() || !object->IsHostile(target) || !ai->CanAcquireTarget(target)) continue;
        IAIActor* targetAI = target->CastToIAIActor();
        CNanoSuit* suit = static_cast<CPlayer*>(player)->GetNanoSuit();
        const int cloak = suit ? suit->GetCloak()->GetState() : 0;
        // Never promote a hidden player using world coordinates. Native close
        // detection, sound and last-known-position memory remain authoritative.
        if (!targetAI || targetAI->GetParameters().m_bInvisible || cloak == CLOAKMODE_CHAMELEON || cloak == CLOAKMODE_REFRACTION) continue;
        SMovementState targetState;
        player->GetMovementController()->GetMovementState(targetState);
        const Vec3 chest = (targetState.eyePosition + targetState.weaponPosition) * 0.5f;
        const Vec3 offset = chest - state.eyePosition;
        const float distance = offset.GetLength();
        if (distance > ai->GetParameters().m_PerceptionParams.sightRange || !object->IsPointInFOVCone(chest)) continue;
        IPhysicalEntity* skip[2] = {};
        int skipCount = 0;
        if (GetEntity()->GetPhysics()) skip[skipCount++] = GetEntity()->GetPhysics();
        if (player->GetEntity()->GetPhysics()) skip[skipCount++] = player->GetEntity()->GetPhysics();
        ray_hit hit;
        if (gEnv->pPhysicalWorld->RayWorldIntersection(state.eyePosition, offset,
            ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid | ent_living,
            rwi_stop_at_pierceable, &hit, 1, skip, skipCount)) continue;
        candidates.push_back({ player, distance, 0, 0 });
    }
    // Count squad reservations once, only if a player is actually visible.
    // Preserve sequential choices made by earlier soldiers this frame.
    if (!candidates.empty())
    {
        IActorIteratorPtr allies = actors->CreateActorIterator();
        while (IActor* ally = allies->Next())
        {
            if (ally == this || ally->IsPlayer() || ally->GetHealth() <= 0 ||
                ally->GetEntity()->GetClass() != GetEntity()->GetClass()) continue;
            IAIObject* allyAI = ally->GetEntity()->GetAI();
            if (!allyAI || allyAI->GetGroupId() != object->GetGroupId()) continue;
            for (Candidate& candidate : candidates)
                if (static_cast<CCoopGrunt*>(ally)->m_preferredTarget == candidate.actor->GetEntityId()) ++candidate.pressure;
        }
        for (Candidate& candidate : candidates)
            candidate.score = 1.0f / (1.0f + candidate.distance / 20.0f) / (1.0f + 0.75f * candidate.pressure);
    }
    Candidate* best = nullptr;
    Candidate* current = nullptr;
    for (Candidate& candidate : candidates)
    {
        if (!best || candidate.score > best->score) best = &candidate;
        if (candidate.actor->GetEntityId() == m_preferredTarget) current = &candidate;
    }
    // Hold a still-visible focus for a second; afterwards a challenger needs a
    // meaningful advantage. Occlusion, cloak, death and disconnect bypass this.
    if (current && (now - m_targetChanged < 1.0f || best->score < current->score * 1.25f)) best = current;
    const EntityId preferred = best ? best->actor->GetEntityId() : 0;
    if (preferred != m_preferredTarget) m_targetChanged = now;
    m_preferredTarget = preferred;
    // The engine only boosts an already perceived, non-memory challenger. Its
    // contribution is capped at 1 and expires after 2s; refresh the chosen
    // challenger rather than caching a permanent additive priority.
    if (best) puppet->UpTargetPriority(best->actor->GetEntity()->GetAI(), 1.0f);
    IAIObject* attention = pipe->GetAttentionTarget();
    IActor* actual = attention ? actors->GetActor(attention->GetEntityID()) : nullptr;
    if (CoopMode::QuietLog()) return;
    CryLogAlways("[CrysisCoop] NPC focus t=%.3f name=%s preferred=%u actual=%u type=%d candidates=%u held=%.3f",
        now, GetEntity()->GetName(), best ? best->actor->GetChannelId() : 0, actual ? actual->GetChannelId() : 0,
        static_cast<int>(pipe->GetAttentionTargetType()), static_cast<unsigned>(candidates.size()), now - m_targetChanged);
    for (const Candidate& candidate : candidates)
        CryLogAlways("[CrysisCoop] NPC priority t=%.3f name=%s channel=%u distance=%.3f pressure=%d score=%.4f preferred=%u actual=%u type=%d held=%.3f",
            now, GetEntity()->GetName(), candidate.actor->GetChannelId(), candidate.distance, candidate.pressure, candidate.score,
            best ? best->actor->GetChannelId() : 0,
            actual ? actual->GetChannelId() : 0, static_cast<int>(pipe->GetAttentionTargetType()), now - m_targetChanged);
}

void CCoopGrunt::SetIK(const SActorFrameMovementParams& params)
{
    m_aimRequested = params.aimIK;
    // Vehicle IK restricts looking to the head so the driver's hands stay on
    // the controls. Keep that native path on remote NPCs as well.
    if (!m_syncEnabled || gEnv->bServer || GetLinkedVehicle() || m_cliVehMode != 0)
    {
        if (!gEnv->bServer && m_cliVehMode != 0) return;
        CPlayer::SetIK(params);
        return;
    }

    if (!m_pAnimatedCharacter) return;
    IAnimationGraphState* pGraph = m_pAnimatedCharacter->GetAnimationGraphState();
    if (!pGraph) return;

    ICharacterInstance* pCharacter = GetEntity()->GetCharacter(0);
    if (!pCharacter) return;
    ISkeletonPose* pSkeletonPose = pCharacter->GetISkeletonPose();
    if (!pSkeletonPose) return;

    SMovementState curMovementState;
    GetMovementController()->GetMovementState(curMovementState);

    const bool hasWeapon = (GetCurrentItem() != nullptr);
    const bool allowLookIK = (!GetAnimatedCharacter() || GetAnimatedCharacter()->IsLookIkAllowed());

    if (params.lookIK && !m_stats.isGrabbed && allowLookIK)
    {
        pSkeletonPose->SetLookIK(true, DEG2RAD(120), params.lookTarget, 0);
    }
    else
    {
        pSkeletonPose->SetLookIK(false, 0, params.lookTarget);
    }

    Vec3 weaponPos = curMovementState.weaponPosition;
    if (weaponPos.len2() < 0.001f)
        weaponPos = GetEntity()->GetWorldPos() + Vec3(0, 0, 1.2f);
    const Vec3 aimTarget = weaponPos + m_renderAim * 10.0f;
    // Aiming follows the server's AI: a soldier running between covers carries
    // the rifle, and inFiring stays positive for ten seconds after a shot.
    const bool aimEnabled = hasWeapon && m_serverAim && allowLookIK;

    pSkeletonPose->SetAimIKFadeOut(aimEnabled ? 0 : 1);
    pSkeletonPose->SetAimIK(aimEnabled, aimTarget);
    pGraph->SetInput(m_inputAiming, aimEnabled ? 1 : 0);
    pGraph->SetInput(m_inputUsingLookIK, int(params.lookIK || aimEnabled));
    m_aimRequested = aimEnabled;
}

// The AI, smart objects and scripts drive these inputs on the server only:
// sitting, sleeping, hand signals, peeking and seat poses. Action holds a state;
// Signal is spent once the graph takes it, so it is sampled twice a frame and counted.
void CCoopGrunt::StartMoveHold(float maxDuration)
{
    if (!m_syncEnabled || !gEnv->bServer || GetHealth() <= 0) return;
    if (GetLinkedVehicle() || GetActorStats()->mountedWeaponID ||
        static_cast<SPlayerStats*>(GetActorStats())->isOnLadder ||
        GetActorStats()->inZeroG || static_cast<SPlayerStats*>(GetActorStats())->isRagDoll)
        return;
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    auto* controller = static_cast<CCoopGruntMovementController*>(GetMovementController());
    if (!rules || rules->Channels().empty() || !controller || !controller->NearPlayer()) return;
    m_moveHoldSeq = static_cast<uint8>((m_moveHoldSeq + 1) & 0xff);
    m_holdSeq = m_moveHoldSeq;
    m_holdUntil = gEnv->pTimer->GetCurrTime() + maxDuration;
    m_input.deltaMovement.zero();
    m_pseudoSpeed = 0.0f;
    rules->ForgetMoveHold(GetEntityId());
    GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
    if (!CoopMode::QuietLog())
        CryLogAlways("[CrysisCoop] NPC move hold start name=%s seq=%u max=%.2f",
            GetEntity()->GetName(), static_cast<unsigned>(m_moveHoldSeq), maxDuration);
}

bool CCoopGrunt::HoldingMovement()
{
    if (!m_syncEnabled || !gEnv->bServer || GetHealth() <= 0) return false;
    if (m_srvVehPhase == SrvVehPhase::PlayingEnter || m_srvVehPhase == SrvVehPhase::PlayingExit) return true;
    if (GetLinkedVehicle() || GetActorStats()->mountedWeaponID ||
        static_cast<SPlayerStats*>(GetActorStats())->isOnLadder ||
        GetActorStats()->inZeroG || static_cast<SPlayerStats*>(GetActorStats())->isRagDoll)
    {
        m_holdSeq = -1;
        return false;
    }
    if (IsStationaryAction(m_action.c_str()))
        return true;
    if (m_holdSeq < 0) return false;
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    const bool done = rules && rules->MoveHoldDone(GetEntityId(), m_holdSeq);
    const bool expired = gEnv->pTimer->GetCurrTime() >= m_holdUntil || !rules || rules->Channels().empty();
    if (done || expired)
    {
        if (!CoopMode::QuietLog())
            CryLogAlways("[CrysisCoop] NPC move hold end name=%s seq=%d reason=%s",
                GetEntity()->GetName(), m_holdSeq, done ? "done" : "timeout");
        m_holdSeq = -1;
        return false;
    }
    return true;
}

void CCoopGrunt::UpdateClientMoveHold()
{
    if (m_activeMoveHoldSeq < 0) return;
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    const float now = gEnv->pTimer->GetCurrTime();
    const float elapsed = now - m_moveHoldStarted;
    if (GetHealth() <= 0 || GetLinkedVehicle() || GetActorStats()->mountedWeaponID ||
        static_cast<SPlayerStats*>(GetActorStats())->isRagDoll || elapsed > 15.0f)
    {
        if (rules) rules->SendMoveHoldDone(GetEntityId(), m_activeMoveHoldSeq);
        m_activeMoveHoldSeq = -1;
        return;
    }
    // Still inside a stationary Action: wait until the server clears it.
    if (IsStationaryAction(m_action.c_str())) return;
    ICharacterInstance* character = GetEntity()->GetCharacter(0);
    ISkeletonAnim* skel = character ? character->GetISkeletonAnim() : nullptr;
    IAnimationSet* animSet = character ? character->GetIAnimationSet() : nullptr;
    bool clipPlaying = false;
    bool stalledAtEnd = false;
    if (skel && animSet)
    {
        const int count = skel->GetNumAnimsInFIFO(0);
        // Layer 0 is a FIFO queue: WaitForAnimation transitions can queue both the
        // blocking clip (e.g. fromPeekIdle, throwGrenade) and the following idle clip
        // at once. Stay held while any non-idle/non-locomotion clip is queued (i > 0)
        // or still playing at the front (i == 0, phase < 0.98).
        for (int i = 0; i < count; ++i)
        {
            const CAnimation& anim = skel->GetAnimFromFIFO(0, i);
            const char* clip = anim.m_LMG0.m_nAnimID[0] >= 0 ? animSet->GetNameByAnimID(anim.m_LMG0.m_nAnimID[0]) : nullptr;
            if (!clip || IsNormalIdleOrLocomotionClip(clip)) continue;
            if (i > 0 || anim.m_fAnimTime < 0.98f)
            {
                clipPlaying = true;
                m_moveHoldClipEndTime = 0.0f;
                break;
            }
            if (count == 1)
                stalledAtEnd = true;
        }
        if (!clipPlaying && stalledAtEnd)
        {
            if (m_moveHoldClipEndTime <= 0.0f) m_moveHoldClipEndTime = now;
            // Allow brief handoff to a chained clip (e.g. toPeekIdle -> fromPeekIdle),
            // but do not stay stuck if a clip repeats its last key indefinitely.
            clipPlaying = (now - m_moveHoldClipEndTime) < 0.35f;
        }
        else if (!clipPlaying)
        {
            m_moveHoldClipEndTime = 0.0f;
        }
    }
    if (clipPlaying)
    {
        m_moveHoldSawClip = true;
        return;
    }
    if (!m_moveHoldSawClip && elapsed < 0.40f) return;
    if (!CoopMode::QuietLog())
        CryLogAlways("[CrysisCoop] NPC move hold client done name=%s seq=%d sawClip=%d elapsed=%.2f",
            GetEntity()->GetName(), m_activeMoveHoldSeq, m_moveHoldSawClip ? 1 : 0, elapsed);
    if (rules) rules->SendMoveHoldDone(GetEntityId(), m_activeMoveHoldSeq);
    m_activeMoveHoldSeq = -1;
}

void CCoopGrunt::SampleAnimationInputs()
{
    IAnimationGraphState* graph = GetAnimationGraphState();
    if (!graph) return;
    char value[256] = {};
    graph->GetInput(graph->GetInputId("Action"), value);
    bool changed = false;
    if (m_action != value)
    {
        const bool wasStationary = IsStationaryAction(m_action.c_str());
        const bool nowStationary = IsStationaryAction(value);
        m_action = value;
        changed = true;
        if (nowStationary)
        {
            m_input.deltaMovement.zero();
            m_pseudoSpeed = 0.0f;
        }
        else if (wasStationary)
            StartMoveHold(4.0f);
    }
    const IAnimationGraphState::InputID signal = graph->GetInputId("Signal");
    graph->GetInput(signal, value);
    if (graph->IsDefaultInputValue(signal))
        m_pendingSignal.clear();
    else if (m_pendingSignal != value)
    {
        m_pendingSignal = value;
        m_signal = value;
        m_signalCount = (m_signalCount + 1) & 0xff;
        changed = true;
        if (IsMovementBlockingSignal(value)) StartMoveHold(5.0f);
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] NPC anim signal sent name=%s signal=%s count=%d", GetEntity()->GetName(), m_signal.c_str(), m_signalCount);
    }
    if (changed) GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
}

void CCoopGrunt::ReplicateAnimation(const char* name, bool signal, bool allowHold, float maxHold)
{
    if (signal)
    {
        m_signal = name;
        m_pendingSignal = name;
        m_signalCount = (m_signalCount + 1) & 0xff;
        if (allowHold && IsMovementBlockingSignal(name)) StartMoveHold(maxHold);
    }
    else
    {
        const bool wasStationary = IsStationaryAction(m_action.c_str());
        const bool nowStationary = IsStationaryAction(name);
        m_action = name;
        if (nowStationary)
        {
            m_input.deltaMovement.zero();
            m_pseudoSpeed = 0.0f;
        }
        else if (wasStationary && allowHold)
            StartMoveHold(4.0f);
    }
    GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
    if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] NPC anim %s sent name=%s value=%s count=%d", signal ? "signal" : "action", GetEntity()->GetName(), name, m_signalCount);
}

bool CCoopGrunt::WeaponAnimationBusy() const
{
    // The server's reload ends on the weapon's reload_time; a clip that runs
    // longer, or a graph that never answers the query, holds shots no further.
    return m_watch.query && m_watch.weapon && gEnv->pTimer->GetCurrTime() - m_watch.applied < 1.5f;
}

bool CCoopGrunt::AimReady()
{
    if (!m_syncEnabled || gEnv->bServer) return true;
    // Seats and mounted guns aim through their own controllers.
    if (GetHealth() <= 0 || GetLinkedVehicle() || GetActorStats()->mountedWeaponID || !GetCurrentItem()) return true;
    // Distant offscreen skeletons are not posed (UpdateClientAnimation); nobody sees their barrel.
    if (GetEntity()->IsHidden() || (!GetGameObject()->IsProbablyVisible() && GetGameObject()->IsProbablyDistant())) return true;
    if (!m_serverAim) return false;
    ICharacterInstance* character = GetEntity()->GetCharacter(0);
    ISkeletonPose* pose = character ? character->GetISkeletonPose() : nullptr;
    return !pose || pose->GetAimIKBlend() >= 0.7f;
}

void CCoopGrunt::IgnoreSignal(const char* name)
{
    m_pendingSignal = name;
}

void CCoopGrunt::ApplyAnimationInputs()
{
    IAnimationGraphState* graph = GetAnimationGraphState();
    if (!graph || GetHealth() <= 0 || static_cast<SPlayerStats*>(GetActorStats())->isRagDoll) return;
    const IAnimationGraphState::InputID action = graph->GetInputId("Action");
    char current[256] = {};
    graph->GetInput(action, current);
    // Each frame, so a graph reset on the client returns to the server's state.
    if (!m_action.empty() && m_action != current)
    {
        graph->SetInput(action, m_action.c_str());
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] NPC anim action applied name=%s action=%s previous=%s", GetEntity()->GetName(), m_action.c_str(), current);
    }
    if (m_appliedSignalCount >= 0 && m_appliedSignalCount != m_signalCount)
    {
        if (!m_signal.empty())
        {
            if (m_watch.graph != graph)
            {
                if (m_watch.graph) m_watch.graph->RemoveListener(&m_watch);
                graph->AddListener("CoopSignal", &m_watch);
                m_watch.graph = graph;
            }
            m_watch.count = m_signalCount;
            m_watch.entered = false;
            m_watch.query = 0;
            m_watch.weapon = IsWeaponSignal(m_signal.c_str());
            m_watch.applied = gEnv->pTimer->GetCurrTime();
            // The server fired every shot still queued here before this signal;
            // replayed now they would leave the muzzle mid-reload.
            if (m_watch.weapon) CoopCombat::DropRemoteShots(GetEntityId());
            graph->SetInput(graph->GetInputId("Signal"), m_signal.c_str(), &m_watch.query);
        }
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] NPC anim signal applied name=%s signal=%s count=%d", GetEntity()->GetName(), m_signal.c_str(), m_signalCount);
        m_appliedSignalCount = m_signalCount;
    }
    if (m_appliedMoveHoldSeq >= 0 && m_appliedMoveHoldSeq != m_moveHoldSeq)
    {
        m_appliedMoveHoldSeq = m_moveHoldSeq;
        if (!GetEntity()->IsHidden() && (GetGameObject()->IsProbablyVisible() || !GetGameObject()->IsProbablyDistant()))
        {
            m_activeMoveHoldSeq = m_moveHoldSeq;
            m_moveHoldStarted = gEnv->pTimer->GetCurrTime();
            m_moveHoldSawClip = false;
            m_moveHoldClipEndTime = 0.0f;
        }
        else
        {
            m_activeMoveHoldSeq = -1;
        }
    }
}

// BasicAI:OnReset activates the nanosuit on the server only (BasicAI.Client:OnInit
// is empty). Create the matching CNanoSuit on clients whenever Properties.bNanoSuit
// is 1, after the character model is loaded so CNanoSuit::Precache picks the right
// US/Asian material set and CPlayer::NetSerialize stays in lockstep with the server.
void CCoopGrunt::EnsureClientNanoSuit()
{
    if (gEnv->bServer || GetNanoSuit()) return;
    IScriptTable* script = GetEntity()->GetScriptTable();
    SmartScriptTable properties;
    int nanoSuit = 0;
    if (!script || !script->GetValue("Properties", properties) ||
        !properties->GetValue("bNanoSuit", nanoSuit) || nanoSuit != 1)
        return;
    ActivateNanosuit(true);
    if (CNanoSuit* suit = GetNanoSuit())
        suit->SelectSuitMaterial();
}

void CCoopGrunt::SampleNanoSuit()
{
    CNanoSuit* suit = GetNanoSuit();
    const uint8 mode = (suit && suit->IsActive() && GetHealth() > 0) ? uint8(suit->GetMode()) : uint8(NANOMODE_LAST);
    if (mode == m_suitMode) return;
    m_suitMode = mode;
    GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
    if (!CoopMode::QuietLog())
        CryLogAlways("[CrysisCoop] NPC suit mode sent name=%s mode=%u energy=%.1f health=%d/%d",
            GetEntity()->GetName(), unsigned(m_suitMode), suit ? suit->GetSuitEnergy() : 0.0f, GetHealth(), GetMaxHealth());
}

void CCoopGrunt::ApplyClientNanoSuit()
{
    if (gEnv->bServer) return;
    if (!GetNanoSuit() && m_suitMode < NANOMODE_LAST)
        EnsureClientNanoSuit();
    CNanoSuit* suit = GetNanoSuit();
    if (!suit) return;
    if (GetHealth() <= 0 || static_cast<SPlayerStats*>(GetActorStats())->isRagDoll)
    {
        if (suit->GetCloak()->IsActive() || suit->GetSoundIsPlaying(ESound_AISuitHumming) ||
            suit->GetSoundIsPlaying(ESound_AISuitCloakFeedback))
            suit->Death();
        return;
    }
    if (GetEntity()->IsHidden())
    {
        if (suit->GetSoundIsPlaying(ESound_AISuitHumming))
            suit->PlaySound(ESound_AISuitHumming, 0.0f, true);
        if (suit->GetSoundIsPlaying(ESound_AISuitCloakFeedback))
            suit->PlaySound(ESound_AISuitCloakFeedback, 0.0f, true);
        return;
    }
    if (m_suitMode >= NANOMODE_LAST)
    {
        if (suit->IsActive())
            suit->Activate(false);
        m_clientSuitApplied = false;
        return;
    }
    if (!suit->IsActive())
        suit->Activate(true);
    const ENanoMode targetMode = ENanoMode(m_suitMode);
    const bool initial = !m_clientSuitApplied;
    if (initial || suit->GetMode() != targetMode)
    {
        suit->SetMode(targetMode, initial, true);
        m_clientSuitApplied = true;
        if (!CoopMode::QuietLog())
            CryLogAlways("[CrysisCoop] NPC suit mode applied name=%s mode=%u initial=%d cloak=%d",
                GetEntity()->GetName(), unsigned(m_suitMode), initial ? 1 : 0, suit->GetCloak()->IsActive() ? 1 : 0);
    }
}

bool CCoopGrunt::NetSerialize(TSerialize ser, EEntityAspects aspect, uint8 profile, int flags)
{
    if (!CPlayer::NetSerialize(ser, aspect, profile, flags)) return false;
    if (!m_syncEnabled || aspect != eEA_GameServerDynamic) return true;
    if (ser.IsWriting())
    {
        CNanoSuit* suit = GetNanoSuit();
        m_suitMode = (suit && suit->IsActive() && GetHealth() > 0) ? uint8(suit->GetMode()) : uint8(NANOMODE_LAST);
    }
    ser.Value("npcSequence", m_sequence, 'ui16');
    m_input.Serialize(ser);
    ser.Value("npcAim", m_aimDirection, 'dir0');
    ser.Value("npcBody", m_bodyDirection, 'dir0');
    ser.Value("npcPseudoSpeed", m_pseudoSpeed);
    ser.Value("npcAiming", m_serverAim, 'bool');
    ser.Value("npcAction", m_action);
    ser.Value("npcSignal", m_signal);
    ser.Value("npcSignalCount", m_signalCount, 'ui8');
    ser.Value("npcMoveHoldSeq", m_moveHoldSeq, 'ui8');
    ser.Value("npcSuitMode", m_suitMode, 'ui3');
    // A late joiner sees the held action, but no signal or hold that was already played.
    if (ser.IsReading() && m_appliedSignalCount < 0) m_appliedSignalCount = m_signalCount;
    if (ser.IsReading() && m_appliedMoveHoldSeq < 0) m_appliedMoveHoldSeq = m_moveHoldSeq;
    if (ser.IsReading()) ApplyClientNanoSuit();
    // Every packet: only the AI checkers read these, and a played session wrote
    // hundreds a second once the cove's boats came in, stalling the frames they hit.
    if (!CoopMode::QuietLog())
    CryLogAlways("[CrysisCoop] NPC input %s name=%s seq=%u stance=%u move=%.3f pseudo=%.3f",
        ser.IsWriting() ? "sent" : "received", GetEntity()->GetName(), m_sequence,
        m_input.stance, m_input.deltaMovement.GetLength(), m_pseudoSpeed);
    return true;
}

bool CCoopGrunt::ShouldSwim()
{
    if (m_syncEnabled && !gEnv->bServer)
        return false;
    return CPlayer::ShouldSwim();
}

void CCoopGrunt::SetStance(EStance stance)
{
    if (m_syncEnabled && !gEnv->bServer)
    {
        if (stance == STANCE_ZEROG || stance == STANCE_SWIM || stance == STANCE_NULL)
        {
            stance = (m_input.stance >= STANCE_STAND && m_input.stance < STANCE_LAST &&
                      m_input.stance != STANCE_ZEROG && m_input.stance != STANCE_SWIM)
                ? static_cast<EStance>(m_input.stance)
                : STANCE_STAND;
        }
    }
    CPlayer::SetStance(stance);
}

void CCoopGrunt::ProcessEvent(SEntityEvent& event)
{
    if (event.event == ENTITY_EVENT_RESET)
    {
        m_colliderApplied = false;
        m_wakeCorpse = false;
        m_nextSkeletonUpdate = 0;
        m_loggedLife = -1;
        m_priorityAI = nullptr;
        m_preferredTarget = 0;
        m_nextTargetEvaluation = 0;
        m_holdSeq = -1;
        m_holdUntil = 0.0f;
        m_activeMoveHoldSeq = -1;
        m_moveHoldStarted = 0.0f;
        m_moveHoldSawClip = false;
        m_moveHoldClipEndTime = 0.0f;
        m_srvVehPhase = SrvVehPhase::None;
        m_srvVehId = 0;
        m_srvVehSeat = 0;
        m_srvVehStarted = 0.0f;
        m_srvVehReadyToFinish = false;
        m_srvVehTriedWalk = false;
        ClearClientVehicleTransition(false);
        m_cliLastSeatVeh = 0;
        m_cliLastSeatAt = 0.0f;
        m_suitMode = uint8(NANOMODE_LAST);
        m_clientSuitApplied = false;
    }
    if (m_syncEnabled && !gEnv->bServer)
    {
        m_stats.inZeroG = false;
        if (event.event == ENTITY_EVENT_PREPHYSICSUPDATE)
        {
            const bool ragdoll = static_cast<SPlayerStats*>(GetActorStats())->isRagDoll;
            const bool articulated = GetEntity()->GetPhysics() && GetEntity()->GetPhysics()->GetType() == PE_ARTICULATED;
            const int alive = GetHealth() > 0 && GetEntity()->GetPhysics() && !ragdoll && !articulated ? 1 : 0;
            if (m_loggedLife != alive)
            {
                CryLogAlways("[CrysisCoop] NPC life name=%s alive=%d health=%d ragdoll=%d articulated=%d",
                    GetEntity()->GetName(), alive, GetHealth(), ragdoll ? 1 : 0, articulated ? 1 : 0);
                m_loggedLife = alive;
            }
        }
    }
    const bool apply = m_syncEnabled && !gEnv->bServer && m_sequence && GetHealth() > 0 &&
        !static_cast<SPlayerStats*>(GetActorStats())->isRagDoll && m_cliVehMode == 0 &&
        event.event == ENTITY_EVENT_PREPHYSICSUPDATE;
    if (apply)
    {
        const float dt = gEnv->pTimer->GetFrameTime();
        if (!m_directionInitialized)
        {
            m_renderLook = m_input.lookDirection;
            m_renderAim = m_aimDirection;
            m_renderBody = m_bodyDirection;
            m_directionInitialized = true;
        }
        const Vec3 previousAim = m_renderAim;
        const float maxAngle = DEG2RAD(180.0f) * dt;
        m_renderLook = TurnDirection(m_renderLook, m_input.lookDirection, maxAngle);
        m_renderAim = TurnDirection(m_renderAim, m_aimDirection, maxAngle);
        m_renderBody = TurnDirection(m_renderBody, m_bodyDirection, maxAngle);
        if (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_perceptionprobe"))
            CryLogAlways("[CrysisCoop] NPC direction name=%s dt=%.5f raw=%.3f step=%.3f error=%.3f",
                GetEntity()->GetName(), dt, RAD2DEG(DirectionAngle(previousAim, m_aimDirection)),
                RAD2DEG(DirectionAngle(previousAim, m_renderAim)), RAD2DEG(DirectionAngle(m_renderAim, m_aimDirection)));
        EStance stance = static_cast<EStance>(m_input.stance);
        if (stance == STANCE_ZEROG || stance == STANCE_SWIM || stance == STANCE_NULL)
            stance = STANCE_STAND;
        const bool firing = GetActorStats()->inFiring > 0.0f;
        if (firing && stance == STANCE_RELAXED)
            stance = STANCE_STAND;
        if (GetStance() != stance)
            SetStance(stance);
        // The recovery above (and a graph reset) set m_stance without the graph: a relaxed
        // crewman kept the graph's combat stance and stood hunched (x_combat_idle_nw).
        else if (m_pAnimatedCharacter && !m_pAnimatedCharacter->InStanceTransition())
            if (IAnimationGraphState* graph = GetAnimationGraphState())
            {
                char current[64] = {};
                graph->GetInput(graph->GetInputId("Stance"), current);
                const char* wanted = GetStanceInfo(stance)->name;
                if (wanted && *wanted && stricmp(current, wanted))
                    m_pAnimatedCharacter->RequestStance(stance, wanted);
            }
        SMovementState state;
        GetMovementController()->GetMovementState(state);
        CMovementRequest request;
        request.SetStance(stance);
        request.AddDeltaMovement(GetBaseQuat().GetInverted().GetNormalized() * m_input.deltaMovement);
        request.SetLookTarget(state.eyePosition + m_renderLook * 10.0f);
        request.SetAimTarget(state.weaponPosition + m_renderAim * 10.0f);
        request.SetBodyTarget(GetEntity()->GetWorldPos() + m_renderBody * 10.0f);
        request.SetAllowStrafing(true);
        request.SetPseudoSpeed(m_pseudoSpeed);
        request.SetLean(m_input.leanl ? -1.0f : (m_input.leanr ? 1.0f : 0.0f));
        if (!GetMovementController()->RequestMovement(request))
            GetMovementController()->RequestMovement(request);
    }
    CPlayer::ProcessEvent(event);
    if (m_syncEnabled && !gEnv->bServer && (event.event == ENTITY_EVENT_HIDE || event.event == ENTITY_EVENT_UNHIDE))
    {
        UpdateClientAnimation();
        if (event.event == ENTITY_EVENT_HIDE)
            m_clientSuitApplied = false;
        ApplyClientNanoSuit();
    }
    if (m_syncEnabled && !gEnv->bServer)
    {
        m_stats.inZeroG = false;
        if (m_stance == STANCE_ZEROG || m_stance == STANCE_SWIM || m_stance == STANCE_NULL)
        {
            m_stance = (m_input.stance >= STANCE_STAND && m_input.stance < STANCE_LAST &&
                        m_input.stance != STANCE_ZEROG && m_input.stance != STANCE_SWIM)
                ? static_cast<EStance>(m_input.stance)
                : STANCE_STAND;
            m_desiredStance = m_stance;
        }
    }
    if (apply && m_appliedSequence != m_sequence)
    {
        m_appliedSequence = m_sequence;
        if (!CoopMode::QuietLog())
        CryLogAlways("[CrysisCoop] NPC input applied name=%s seq=%u stance=%u move=%.3f health=%d pseudo=%.3f",
            GetEntity()->GetName(), m_sequence, m_input.stance, m_input.deltaMovement.GetLength(), GetHealth(), m_pseudoSpeed);
    }
}

namespace
{
bool VehicleLogEnabled()
{
    static int cached = -1;
    if (cached < 0)
        cached = (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_vehlog") ||
            gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Post, "coop_vehlog")) ? 1 : 0;
    return cached != 0 || !CoopMode::QuietLog();
}
}

void CCoopGrunt::InstallVehicleScript(IScriptTable* rules)
{
    if (!rules || !gEnv->pScriptSystem || rules->GetValueType("CoopVehicleStartEnter") == svtFunction) return;
    auto bind = [&](const char* name, int (*fn)(IFunctionHandler*)) {
        IScriptTable::SUserFunctionDesc desc;
        desc.sFunctionName = name;
        desc.nParamIdOffset = 1;
        desc.pFunctor = functor_ret(fn);
        rules->AddFunction(desc);
    };
    bind("CoopVehicleStartEnter", &ScriptVehicleStartEnter);
    bind("CoopVehicleApproachFailed", &ScriptVehicleApproachFailed);
    bind("CoopVehicleCancel", &ScriptVehicleCancel);
    bind("CoopVehicleStartExit", &ScriptVehicleStartExit);
    bind("CoopVehicleVacateSeat", &ScriptVehicleVacateSeat);
}

IEntity* CCoopGrunt::LinkToVehicle(EntityId vehicleId)
{
    if (m_syncEnabled && !gEnv->bServer && vehicleId == 0)
        if (IVehicle* current = GetLinkedVehicle())
        {
            m_cliLastSeatVeh = current->GetEntityId();
            m_cliLastSeatTM = GetEntity()->GetWorldTM();
            m_cliLastSeatAt = gEnv->pTimer->GetCurrTime();
        }
    return CPlayer::LinkToVehicle(vehicleId);
}

void CCoopGrunt::VehicleWatch::SetOutput(const char* output, const char* value)
{
    if (!owner || !output || !value || !*value) return;
    if (stricmp(output, "VehicleAnimation") != 0) return;
    IVehicle* vehicle = owner->m_cliVehId ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(owner->m_cliVehId) : nullptr;
    if (vehicle) PlayVehicleDoorAnimation(vehicle, value);
    if (VehicleLogEnabled())
        CryLogAlways("[CrysisCoop] NPC vehicle door anim name=%s vehicle=%s anim=%s",
            owner->GetEntity()->GetName(), vehicle ? vehicle->GetEntity()->GetName() : "none", value);
}

void CCoopGrunt::VehicleWatch::QueryComplete(TAnimationGraphQueryID id, bool succeeded)
{
    if (!query || id != query) return;
    query = 0;
    queryDone = true;
    if (VehicleLogEnabled() && owner)
        CryLogAlways("[CrysisCoop] NPC vehicle query done name=%s mode=%u succeeded=%d state=%s",
            owner->GetEntity()->GetName(), unsigned(owner->m_cliVehMode), succeeded ? 1 : 0,
            graph ? graph->GetCurrentStateName() : "none");
}

bool CCoopGrunt::StartServerVehicleEnter(EntityId vehicleId, int seatId)
{
    if (!m_syncEnabled || !gEnv->bServer || GetHealth() <= 0 || GetLinkedVehicle()) return false;
    if (static_cast<SPlayerStats*>(GetActorStats())->isRagDoll) return false;
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(vehicleId);
    if (!vehicle || vehicle->IsDestroyed()) return false;
    IVehicleSeat* seat = vehicle->GetSeatById(TVehicleSeatId(seatId));
    if (!seat) return false;
    bool vacated = false;
    if (seat->GetPassenger() && seat->GetPassenger() != GetEntityId())
    {
        auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
        if (!rules || !rules->VacateSeatForFriendlyAI(this, vehicle, seat)) return false;
        vacated = true;
    }
    Matrix34 enterTM(IDENTITY);
    if (!GetVehicleEnterTM(vehicle, TVehicleSeatId(seatId), enterTM)) return false;

    m_srvVehId = vehicleId;
    m_srvVehSeat = seatId;
    m_srvVehStarted = gEnv->pTimer->GetCurrTime();
    m_srvVehMinEnterAt = vacated ? (m_srvVehStarted + 0.30f) : 0.0f;
    m_srvVehApproachTimeout = 12.0f;
    m_srvVehReadyToFinish = false;
    m_srvVehTriedWalk = false;

    const Vec3 enterPos = enterTM.GetTranslation();
    const Vec3 enterDir = HorizontalRotationFromTM(enterTM).GetColumn1();
    const Vec3 curPos = GetEntity()->GetWorldPos();
    const float dist = Vec2(curPos - enterPos).GetLength();
    const float dz = fabsf(curPos.z - enterPos.z);

    if (VehicleLogEnabled())
        CryLogAlways("[CrysisCoop] NPC vehicle enter start name=%s vehicle=%s seat=%d dist=%.2f dz=%.2f enter=%.2f,%.2f,%.2f",
            GetEntity()->GetName(), vehicle->GetEntity()->GetName(), seatId, dist, dz, enterPos.x, enterPos.y, enterPos.z);

    if (dist <= 1.0f && dz <= 1.5f)
    {
        BeginServerEnterClip();
        return true;
    }

    m_srvVehPhase = SrvVehPhase::ApproachingEnter;
    SActorTargetParams target;
    target.location = enterPos;
    target.direction = enterDir;
    target.locationRadius = 0.6f;
    target.startRadius = 1.0f;
    target.directionRadius = DEG2RAD(60.0f);
    target.speed = 1.0f;
    target.stance = STANCE_STAND;
    target.triggerUser = eAGTU_VehicleSystem;
    target.pQueryStart = &m_srvVehIgnoredStart;
    target.pQueryEnd = &m_srvVehIgnoredEnd;
    CMovementRequest req;
    req.SetActorTarget(target);
    GetMovementController()->RequestMovement(req);
    return true;
}

bool CCoopGrunt::OnServerVehicleApproachFailed()
{
    if (!m_syncEnabled || !gEnv->bServer || m_srvVehPhase != SrvVehPhase::ApproachingEnter) return false;
    if (GetHealth() <= 0 || static_cast<SPlayerStats*>(GetActorStats())->isRagDoll)
    {
        CancelServerVehicleTransition();
        return false;
    }
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(m_srvVehId);
    if (!vehicle || vehicle->IsDestroyed())
    {
        CancelServerVehicleTransition();
        return false;
    }
    Matrix34 enterTM(IDENTITY);
    if (!GetVehicleEnterTM(vehicle, TVehicleSeatId(m_srvVehSeat), enterTM))
    {
        CancelServerVehicleTransition();
        return false;
    }
    const float dist = GetEntity()->GetWorldPos().GetDistance(enterTM.GetTranslation());
    if (VehicleLogEnabled())
        CryLogAlways("[CrysisCoop] NPC vehicle approach failed name=%s vehicle=%s seat=%d dist=%.2f triedWalk=%d",
            GetEntity()->GetName(), vehicle->GetEntity()->GetName(), m_srvVehSeat, dist, m_srvVehTriedWalk ? 1 : 0);
    if (dist > 1.8f && !m_srvVehTriedWalk)
    {
        // action_enter sends SETUP_ENTERING before its approach, from any distance
        // (Exodus' Keegan starts 46 m away when his sprint to the LTVs did not move him),
        // and its 0 m animtarget approach fails at once without the seat's animated enter.
        // Walk up beside the door as the original would, however far away.
        m_srvVehTriedWalk = true;
        m_srvVehStarted = gEnv->pTimer->GetCurrTime();
        m_srvVehApproachTimeout = 8.0f + dist / 3.0f;
        Vec3 outward = enterTM.GetTranslation() - vehicle->GetEntity()->GetWorldPos();
        outward.z = 0.0f;
        if (outward.GetLengthSquared() > 0.01f) outward.Normalize();
        else outward = HorizontalRotationFromTM(enterTM).GetColumn1();
        Vec3 walkPos = enterTM.GetTranslation() + outward * 0.9f;
        if (IAIObject* ai = GetEntity()->GetAI())
        {
            Vec3 valid(ZERO);
            if (ai->GetValidPositionNearby(walkPos, valid) && valid.GetDistance(enterTM.GetTranslation()) <= 2.5f)
                walkPos = valid;
        }
        if (IAnimationGraphState* graph = GetAnimationGraphState())
            graph->ClearTrigger(eAGTU_VehicleSystem);
        string lua;
        lua.Format(
            "local e = System.GetEntity(%u); if e then "
            "AI.SetRefPointPosition(e.id, {x=%.3f, y=%.3f, z=%.3f}); "
            "e:SelectPipe(0, 'coop_veh_walk'); end",
            unsigned(GetEntityId()), walkPos.x, walkPos.y, walkPos.z);
        gEnv->pScriptSystem->ExecuteBuffer(lua.c_str(), lua.size(), "CoopVehWalkFallback");
        if (VehicleLogEnabled())
            CryLogAlways("[CrysisCoop] NPC vehicle walk fallback name=%s vehicle=%s seat=%d dist=%.2f target=%.2f,%.2f,%.2f",
                GetEntity()->GetName(), vehicle->GetEntity()->GetName(), m_srvVehSeat, dist, walkPos.x, walkPos.y, walkPos.z);
        return true;
    }
    // Keep the mission moving when steep terrain or vehicle collision blocks the last metres.
    BeginServerEnterClip();
    return true;
}

void CCoopGrunt::CancelServerVehicleTransition()
{
    if (!gEnv->bServer || m_srvVehPhase == SrvVehPhase::None) return;
    const SrvVehPhase prev = m_srvVehPhase;
    const EntityId vehId = m_srvVehId;
    const int seatId = m_srvVehSeat;
    m_srvVehPhase = SrvVehPhase::None;
    m_srvVehId = 0;
    m_srvVehSeat = 0;
    m_srvVehReadyToFinish = false;
    m_srvVehTriedWalk = false;
    m_srvVehMinEnterAt = 0.0f;
    if (IAnimationGraphState* graph = GetAnimationGraphState())
        graph->ClearTrigger(eAGTU_VehicleSystem);
    if (prev == SrvVehPhase::PlayingEnter || prev == SrvVehPhase::PlayingExit)
    {
        if (GetHealth() > 0 && !GetLinkedVehicle())
        {
            GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Alive);
            if (prev == SrvVehPhase::PlayingExit) HolsterItem(false);
        }
        if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules()))
            rules->SendVehicleTransition(GetEntityId(), vehId, uint8(seatId), 0, m_srvVehSeq);
    }
    if (VehicleLogEnabled())
        CryLogAlways("[CrysisCoop] NPC vehicle transition cancelled name=%s prev=%u", GetEntity()->GetName(), unsigned(prev));
}

bool CCoopGrunt::StartServerVehicleExit(EntityId vehicleId)
{
    if (!m_syncEnabled || !gEnv->bServer || GetHealth() <= 0) return false;
    if (static_cast<SPlayerStats*>(GetActorStats())->isRagDoll) return false;
    if (m_srvVehPhase == SrvVehPhase::PlayingExit) return true;
    IVehicle* vehicle = GetLinkedVehicle();
    if (!vehicle || vehicle->GetEntityId() != vehicleId || vehicle->IsDestroyed()) return false;
    IVehicleSeat* seat = vehicle->GetSeatForPassenger(GetEntityId());
    if (!seat) return false;
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    auto* controller = static_cast<CCoopGruntMovementController*>(GetMovementController());
    if (!rules || rules->Channels().empty() || !controller || !controller->NearPlayer() || GetEntity()->IsHidden())
        return false;
    // Fast-moving vehicles (emergency bailouts) exit immediately.
    if (IPhysicalEntity* vphys = vehicle->GetEntity()->GetPhysics())
    {
        pe_status_dynamics dyn;
        if (vphys->GetStatus(&dyn) && dyn.v.GetLengthSquared() > 25.0f) return false;
    }

    m_srvVehPhase = SrvVehPhase::PlayingExit;
    m_srvVehId = vehicleId;
    m_srvVehSeat = int(seat->GetSeatId());
    m_srvVehStarted = gEnv->pTimer->GetCurrTime();
    m_srvVehReadyToFinish = false;
    m_srvVehTriedWalk = false;
    m_srvVehMinEnterAt = 0.0f;
    m_srvVehSeq = static_cast<uint8>((m_srvVehSeq % 250) + 1);
    // Free the seat immediately so sibling NPCs or players exiting the same vehicle
    // cannot trigger CVehicleSeat::Serialize to pull this NPC back in while its exit
    // clip plays on clients. Hold physics (eAP_Linked) and AI (HoldingMovement + delayed
    // exited_vehicle signal) until the exit clip finishes.
    seat->Exit(false, true);
    HolsterItem(true);
    m_input.deltaMovement.zero();
    m_pseudoSpeed = 0.0f;
    if (GetHealth() > 0 && !GetLinkedVehicle())
        GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Linked);
    GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
    rules->ForgetVehicleTransDone(GetEntityId());
    rules->SendVehicleTransition(GetEntityId(), vehicleId, uint8(m_srvVehSeat), 2, m_srvVehSeq);
    if (VehicleLogEnabled())
        CryLogAlways("[CrysisCoop] NPC vehicle exit clip start name=%s vehicle=%s seat=%d seq=%u",
            GetEntity()->GetName(), vehicle->GetEntity()->GetName(), m_srvVehSeat, unsigned(m_srvVehSeq));
    return true;
}

void CCoopGrunt::BeginServerEnterClip()
{
    if (IAnimationGraphState* graph = GetAnimationGraphState())
        graph->ClearTrigger(eAGTU_VehicleSystem);
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(m_srvVehId);
    if (!vehicle || vehicle->IsDestroyed() || GetHealth() <= 0)
    {
        CancelServerVehicleTransition();
        return;
    }
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    auto* controller = static_cast<CCoopGruntMovementController*>(GetMovementController());
    if (!rules || rules->Channels().empty() || !controller || !controller->NearPlayer() || GetEntity()->IsHidden())
    {
        m_srvVehPhase = SrvVehPhase::PlayingEnter;
        m_srvVehReadyToFinish = true;
        FinishServerEnter();
        return;
    }
    Matrix34 enterTM(IDENTITY);
    if (GetVehicleEnterTM(vehicle, TVehicleSeatId(m_srvVehSeat), enterTM))
    {
        const Matrix34 tm = Matrix34::Create(Vec3(1, 1, 1), HorizontalRotationFromTM(enterTM), enterTM.GetTranslation());
        GetEntity()->SetWorldTM(tm);
    }
    m_srvVehPhase = SrvVehPhase::PlayingEnter;
    m_srvVehStarted = gEnv->pTimer->GetCurrTime();
    m_srvVehReadyToFinish = false;
    m_srvVehSeq = static_cast<uint8>((m_srvVehSeq % 250) + 1);
    m_input.deltaMovement.zero();
    m_pseudoSpeed = 0.0f;
    // Pause PE_LIVING snapshot overwrites while clients play the enter animation root motion.
    GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Linked);
    GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
    rules->ForgetVehicleTransDone(GetEntityId());
    rules->SendVehicleTransition(GetEntityId(), m_srvVehId, uint8(m_srvVehSeat), 1, m_srvVehSeq);
    if (VehicleLogEnabled())
        CryLogAlways("[CrysisCoop] NPC vehicle enter clip start name=%s vehicle=%s seat=%d seq=%u",
            GetEntity()->GetName(), vehicle->GetEntity()->GetName(), m_srvVehSeat, unsigned(m_srvVehSeq));
}

void CCoopGrunt::FinishServerEnter()
{
    static float s_lastEnterFinish = -10.0f;
    const float now = gEnv->pTimer->GetCurrTime();
    // Space simultaneous seat completions so a FlowGraph Math:Counter counts each one.
    if (now - s_lastEnterFinish < 0.25f || now < m_srvVehMinEnterAt)
    {
        m_srvVehReadyToFinish = true;
        return;
    }
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(m_srvVehId);
    IVehicleSeat* seat = vehicle && !vehicle->IsDestroyed() ? vehicle->GetSeatById(TVehicleSeatId(m_srvVehSeat)) : nullptr;
    if (seat && seat->GetPassenger() && seat->GetPassenger() != GetEntityId())
    {
        auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
        if (rules && rules->VacateSeatForFriendlyAI(this, vehicle, seat))
        {
            m_srvVehMinEnterAt = now + 0.30f;
            m_srvVehReadyToFinish = true;
            return;
        }
    }
    const EntityId vehId = m_srvVehId;
    const int seatId = m_srvVehSeat;
    m_srvVehPhase = SrvVehPhase::None;
    m_srvVehId = 0;
    m_srvVehSeat = 0;
    m_srvVehReadyToFinish = false;
    m_srvVehTriedWalk = false;
    m_srvVehMinEnterAt = 0.0f;
    const bool ok = seat && GetHealth() > 0 && seat->Enter(GetEntityId(), false);
    if (ok)
    {
        s_lastEnterFinish = now;
        if (VehicleLogEnabled())
            CryLogAlways("[CrysisCoop] NPC vehicle enter done name=%s vehicle=%s seat=%d",
                GetEntity()->GetName(), vehicle->GetEntity()->GetName(), seatId);
    }
    else
    {
        if (GetHealth() > 0 && !GetLinkedVehicle())
            GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Alive);
        if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules()))
            rules->SendVehicleTransition(GetEntityId(), vehId, uint8(seatId), 0, m_srvVehSeq);
        if (VehicleLogEnabled())
            CryLogAlways("[CrysisCoop] NPC vehicle enter finish failed name=%s vehicle=%u seat=%d",
                GetEntity()->GetName(), vehId, seatId);
    }
}

void CCoopGrunt::FinishServerExit()
{
    const EntityId vehId = m_srvVehId;
    const int seatId = m_srvVehSeat;
    m_srvVehPhase = SrvVehPhase::None;
    m_srvVehId = 0;
    m_srvVehSeat = 0;
    m_srvVehReadyToFinish = false;
    m_srvVehTriedWalk = false;
    m_srvVehMinEnterAt = 0.0f;
    if (IVehicle* linked = GetLinkedVehicle())
        if (IVehicleSeat* seat = linked->GetSeatForPassenger(GetEntityId()))
            seat->Exit(false, true);
    if (GetHealth() > 0 && !GetLinkedVehicle())
    {
        GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Alive);
        HolsterItem(false);
    }
    if (IAIObject* ai = GetEntity()->GetAI())
        gEnv->pAISystem->SendSignal(SIGNALFILTER_SENDER, 0, "exited_vehicle", ai);
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(vehId);
    if (VehicleLogEnabled())
        CryLogAlways("[CrysisCoop] NPC vehicle exit done name=%s vehicle=%s seat=%d",
            GetEntity()->GetName(), vehicle ? vehicle->GetEntity()->GetName() : "none", seatId);
}

void CCoopGrunt::UpdateServerVehicleTransition()
{
    if (m_srvVehPhase == SrvVehPhase::None) return;
    const float now = gEnv->pTimer->GetCurrTime();
    const float elapsed = now - m_srvVehStarted;
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(m_srvVehId);
    const bool dead = GetHealth() <= 0 || static_cast<SPlayerStats*>(GetActorStats())->isRagDoll;
    if (dead || !vehicle || vehicle->IsDestroyed())
    {
        if (m_srvVehPhase == SrvVehPhase::PlayingExit && !dead)
            FinishServerExit();
        else
            CancelServerVehicleTransition();
        return;
    }
    if (m_srvVehPhase == SrvVehPhase::ApproachingEnter)
    {
        if (GetLinkedVehicle())
        {
            CancelServerVehicleTransition();
            return;
        }
        Matrix34 enterTM(IDENTITY);
        if (!GetVehicleEnterTM(vehicle, TVehicleSeatId(m_srvVehSeat), enterTM))
        {
            CancelServerVehicleTransition();
            return;
        }
        const Vec3 enterPos = enterTM.GetTranslation();
        const Vec3 curPos = GetEntity()->GetWorldPos();
        const float dist = Vec2(curPos - enterPos).GetLength();
        const float dz = fabsf(curPos.z - enterPos.z);
        const SAnimationTarget* target = GetAnimationGraphState() ? GetAnimationGraphState()->GetAnimationTarget() : nullptr;
        const float arriveDist = m_srvVehTriedWalk ? 1.6f : 1.2f;
        const bool arrived = (target && target->activated) || (dist <= arriveDist && dz <= 1.5f);
        if (arrived || elapsed >= m_srvVehApproachTimeout)
            BeginServerEnterClip();
        return;
    }
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    const bool clientDone = m_srvVehReadyToFinish || (rules && rules->VehicleTransDone(GetEntityId(), m_srvVehSeq));
    const bool expired = elapsed >= 4.5f || !rules || rules->Channels().empty();
    if (m_srvVehPhase == SrvVehPhase::PlayingEnter)
    {
        if (clientDone || expired)
        {
            if (VehicleLogEnabled() && !m_srvVehReadyToFinish)
                CryLogAlways("[CrysisCoop] NPC vehicle enter clip %s name=%s seq=%u elapsed=%.2f",
                    clientDone ? "done" : "timeout", GetEntity()->GetName(), unsigned(m_srvVehSeq), elapsed);
            FinishServerEnter();
        }
    }
    else if (m_srvVehPhase == SrvVehPhase::PlayingExit)
    {
        if (clientDone || expired)
        {
            if (VehicleLogEnabled())
                CryLogAlways("[CrysisCoop] NPC vehicle exit clip %s name=%s seq=%u elapsed=%.2f",
                    clientDone ? "done" : "timeout", GetEntity()->GetName(), unsigned(m_srvVehSeq), elapsed);
            FinishServerExit();
        }
    }
}

void CCoopGrunt::ClearClientVehicleTransition(bool resetGraph)
{
    if (m_vehWatch.graph)
    {
        m_vehWatch.graph->RemoveListener(&m_vehWatch);
        m_vehWatch.graph = nullptr;
    }
    m_vehWatch.query = 0;
    m_vehWatch.queryDone = false;
    const uint8 prevMode = m_cliVehMode;
    m_cliVehMode = 0;
    m_cliVehId = 0;
    m_cliVehSeat = 0;
    m_cliVehExitArmed = false;
    m_cliVehExitWarmup = 0;
    m_cliVehSawTransition = false;
    m_cliVehSentDone = false;
    m_cliVehDoneAt = 0.0f;
    m_cliVehClipEndAt = 0.0f;
    if (prevMode != 0 && m_pAnimatedCharacter && !GetLinkedVehicle())
    {
        SAnimatedCharacterParams params = m_pAnimatedCharacter->GetParams();
        params.flags &= ~eACF_NoLMErrorCorrection;
        m_pAnimatedCharacter->SetParams(params);
        m_pAnimatedCharacter->RequestPhysicalColliderMode(eColliderMode_Undefined, eColliderModeLayer_Game, "CoopVehicleTrans");
    }
    if (prevMode == 2 && !GetLinkedVehicle())
    {
        if (IAnimationGraphState* graph = GetAnimationGraphState())
            graph->SetInput("VehicleSeat", 0);
        if (GetHealth() > 0) HolsterItem(false);
    }
    if (resetGraph && !GetLinkedVehicle())
        if (IAnimationGraphState* graph = GetAnimationGraphState())
        {
            graph->SetInput("Vehicle", "none");
            graph->SetInput("VehicleSeat", 0);
            graph->ForceTeleportToQueriedState();
        }
}

void CCoopGrunt::OnClientVehicleTransition(EntityId vehicleId, uint8 seatId, uint8 mode, uint8 seq)
{
    if (!m_syncEnabled || gEnv->bServer) return;
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    if (mode == 0)
    {
        ClearClientVehicleTransition(true);
        return;
    }
    ClearClientVehicleTransition(false);
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(vehicleId);
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatById(TVehicleSeatId(seatId)) : nullptr;
    IAnimationGraphState* graph = GetAnimationGraphState();
    if (!vehicle || !seat || !graph || GetHealth() <= 0 || static_cast<SPlayerStats*>(GetActorStats())->isRagDoll)
    {
        if (rules) rules->SendVehicleTransDone(GetEntityId(), seq);
        return;
    }
    const VehicleSeatInfo info = ReadVehicleSeatInfo(vehicle, TVehicleSeatId(seatId));
    const float now = gEnv->pTimer->GetCurrTime();

    if (mode == 1)
    {
        if (GetLinkedVehicle())
        {
            if (rules) rules->SendVehicleTransDone(GetEntityId(), seq);
            return;
        }
        Matrix34 enterTM(IDENTITY);
        if (GetVehicleEnterTM(vehicle, TVehicleSeatId(seatId), enterTM))
        {
            const Matrix34 tm = Matrix34::Create(Vec3(1, 1, 1), HorizontalRotationFromTM(enterTM), enterTM.GetTranslation());
            GetEntity()->SetWorldTM(tm);
            if (m_pAnimatedCharacter) m_pAnimatedCharacter->ForceTeleportAnimationToEntity();
        }
        if (m_pAnimatedCharacter)
        {
            SAnimatedCharacterParams params = m_pAnimatedCharacter->GetParams();
            params.flags |= eACF_NoLMErrorCorrection;
            m_pAnimatedCharacter->SetParams(params);
            m_pAnimatedCharacter->RequestPhysicalColliderMode(eColliderMode_Disabled, eColliderModeLayer_Game, "CoopVehicleTrans");
        }
        m_cliVehMode = 1;
        m_cliVehId = vehicleId;
        m_cliVehSeat = seatId;
        m_cliVehSeq = seq;
        m_cliVehStarted = now;
        m_vehWatch.graph = graph;
        m_vehWatch.query = 0;
        m_vehWatch.queryDone = false;
        graph->AddListener("CoopVehTrans", &m_vehWatch);
        graph->SetInput("PseudoSpeed", 0.0f);
        graph->SetInput("Action", "idle");
        graph->SetInput("Stance", "combat");
        graph->SetInput("Vehicle", info.agVehicle.c_str());
        graph->SetInput("VehicleSeat", info.agSeat, &m_vehWatch.query);
        UpdateClientAnimation();
        if (VehicleLogEnabled())
            CryLogAlways("[CrysisCoop] NPC vehicle client enter start name=%s vehicle=%s agVeh=%s agSeat=%d seq=%u state=%s",
                GetEntity()->GetName(), vehicle->GetEntity()->GetName(), info.agVehicle.c_str(), info.agSeat,
                unsigned(seq), graph->GetCurrentStateName());
    }
    else if (mode == 2)
    {
        // Determine the exact seated world transform before detaching: if the server's seat
        // unlink arrived just before this RMI, reuse the cached detach transform or sitHelper.
        Matrix34 savedSeatTM = GetEntity()->GetWorldTM();
        if (GetLinkedVehicle() == vehicle)
        {
            if (seat->GetPassenger() == GetEntityId())
                seat->Exit(false, true);
        }
        else if (m_cliLastSeatVeh == vehicleId && now - m_cliLastSeatAt < 1.5f)
            savedSeatTM = m_cliLastSeatTM;
        else if (IVehicleHelper* sit = seat->GetSitHelper())
            savedSeatTM = sit->GetWorldTM();

        // Keep weapon holstered during the exit clip (Exit(false, true) unholsters it,
        // which would force Item="Rifle" + select and abort the NW VehicleTransition).
        HolsterItem(true);
        m_cliExitSeatTM = savedSeatTM;
        GetEntity()->SetWorldTM(savedSeatTM);
        if (m_pAnimatedCharacter)
        {
            SAnimatedCharacterParams params = m_pAnimatedCharacter->GetParams();
            params.flags |= eACF_NoLMErrorCorrection;
            m_pAnimatedCharacter->SetParams(params);
            m_pAnimatedCharacter->ForceTeleportAnimationToEntity();
            m_pAnimatedCharacter->RequestPhysicalColliderMode(eColliderMode_Disabled, eColliderModeLayer_Game, "CoopVehicleTrans");
        }
        m_cliVehMode = 2;
        m_cliVehId = vehicleId;
        m_cliVehSeat = seatId;
        m_cliVehSeq = seq;
        m_cliVehStarted = now;
        m_cliVehExitArmed = false;
        m_cliVehExitWarmup = 0;
        m_vehWatch.graph = graph;
        m_vehWatch.query = 0;
        m_vehWatch.queryDone = false;
        graph->AddListener("CoopVehTrans", &m_vehWatch);
        // Step 0: teleport the graph into the seated state first. ForceTeleportToQueriedState()
        // is deferred until the next graph update, so Vehicle="none" is set on the following tick
        // once the seated pose is active; otherwise the deferred teleport skips the exit clip.
        graph->SetInput("PseudoSpeed", 0.0f);
        graph->SetInput("Action", "idle");
        graph->SetInput("Stance", "combat");
        graph->SetInput("Item", "nw");
        graph->SetInput("Vehicle", info.agVehicle.c_str());
        graph->SetInput("VehicleSeat", info.agSeat);
        graph->ForceTeleportToQueriedState();
        UpdateClientAnimation();
        if (VehicleLogEnabled())
            CryLogAlways("[CrysisCoop] NPC vehicle client exit start name=%s vehicle=%s agVeh=%s agSeat=%d seq=%u state=%s",
                GetEntity()->GetName(), vehicle->GetEntity()->GetName(), info.agVehicle.c_str(), info.agSeat,
                unsigned(seq), graph->GetCurrentStateName());
    }
}

void CCoopGrunt::UpdateClientVehicleTransition()
{
    if (m_cliVehMode == 0) return;
    const float now = gEnv->pTimer->GetCurrTime();
    const float elapsed = now - m_cliVehStarted;
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    if (GetHealth() <= 0 || static_cast<SPlayerStats*>(GetActorStats())->isRagDoll)
    {
        ClearClientVehicleTransition(false);
        return;
    }

    if (m_cliVehSentDone)
    {
        // Hold until the server's seat link arrives (enter) or a brief handoff elapses (exit).
        const bool settled = (m_cliVehMode == 1 && GetLinkedVehicle() != nullptr) ||
            (m_cliVehMode == 2 && !GetLinkedVehicle()) || (now - m_cliVehDoneAt >= 1.5f);
        if (settled)
            ClearClientVehicleTransition(false);
        return;
    }

    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(m_cliVehId);
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatById(TVehicleSeatId(m_cliVehSeat)) : nullptr;
    IAnimationGraphState* graph = GetAnimationGraphState();
    const char* state = graph ? graph->GetCurrentStateName() : "";

    if (m_cliVehMode == 1 && GetLinkedVehicle() != nullptr)
    {
        ClearClientVehicleTransition(false);
        return;
    }

    if (m_cliVehMode == 2 && !m_cliVehExitArmed)
    {
        GetEntity()->SetWorldTM(m_cliExitSeatTM);
        if (m_pAnimatedCharacter) m_pAnimatedCharacter->ForceTeleportAnimationToEntity();
        ++m_cliVehExitWarmup;
        // Wait at least 3 ticks so PostAnimationUpdate() consumes ForceTeleportToQueriedState()
        // and settles into the seated idle state before we request Vehicle="none".
        if (m_cliVehExitWarmup >= 3 && (IsVehicleSeatedStateName(state) || elapsed >= 0.3f))
        {
            m_cliVehExitArmed = true;
            m_cliVehStarted = now;
            if (graph)
            {
                // Keep VehicleSeat at the seat number during exit, matching CVehicleSeat::Exit(true, false);
                // setting VehicleSeat=0 before exiting skips the VehicleTransition exit state.
                graph->SetInput("Item", "nw");
                graph->SetInput("Vehicle", "none", &m_vehWatch.query);
            }
            if (VehicleLogEnabled())
                CryLogAlways("[CrysisCoop] NPC vehicle client exit armed name=%s seat=%u state=%s warmup=%u",
                    GetEntity()->GetName(), unsigned(m_cliVehSeat), state, unsigned(m_cliVehExitWarmup));
        }
        return;
    }

    // Inspect Layer 0 FIFO for active enter/exit transition clips.
    bool transClipPlaying = false;
    bool stalledAtEnd = false;
    const char* topClip = "none";
    float topPhase = 0.0f;
    ICharacterInstance* character = GetEntity()->GetCharacter(0);
    ISkeletonAnim* skel = character ? character->GetISkeletonAnim() : nullptr;
    IAnimationSet* animSet = character ? character->GetIAnimationSet() : nullptr;
    if (skel && animSet)
    {
        const int count = skel->GetNumAnimsInFIFO(0);
        for (int i = 0; i < count; ++i)
        {
            const CAnimation& anim = skel->GetAnimFromFIFO(0, i);
            const char* clip = anim.m_LMG0.m_nAnimID[0] >= 0 ? animSet->GetNameByAnimID(anim.m_LMG0.m_nAnimID[0]) : nullptr;
            if (i == 0 && clip) { topClip = clip; topPhase = anim.m_fAnimTime; }
            if (!clip) continue;
            const bool isTransitionClip = (m_cliVehMode == 1)
                ? (IsVehicleEnterStateName(clip) || (!IsNormalIdleOrLocomotionClip(clip) && !IsVehicleSeatedStateName(clip)))
                : !IsNormalIdleOrLocomotionClip(clip);
            if (!isTransitionClip) continue;
            if (i > 0 || anim.m_fAnimTime < 0.96f)
            {
                transClipPlaying = true;
                m_cliVehClipEndAt = 0.0f;
                break;
            }
            if (count == 1) stalledAtEnd = true;
        }
        if (!transClipPlaying && stalledAtEnd)
        {
            if (m_cliVehClipEndAt <= 0.0f) m_cliVehClipEndAt = now;
            transClipPlaying = (now - m_cliVehClipEndAt) < 0.25f;
        }
        else if (!transClipPlaying)
            m_cliVehClipEndAt = 0.0f;
    }

    const bool inTransitionState = (m_cliVehMode == 1) ? IsVehicleEnterStateName(state) : IsVehicleExitStateName(state);
    if (inTransitionState || transClipPlaying)
        m_cliVehSawTransition = true;

    const bool reachedTarget = (m_cliVehMode == 1)
        ? (IsVehicleSeatedStateName(state) && !inTransitionState && !transClipPlaying)
        : (!inTransitionState && !IsVehicleSeatedStateName(state) && !transClipPlaying);

    if (VehicleLogEnabled() && now >= m_nextClipLog)
    {
        m_nextClipLog = now + 0.25f;
        const Vec3 pos = GetEntity()->GetWorldPos();
        Vec3 anim = pos;
        if (m_pAnimatedCharacter) anim = m_pAnimatedCharacter->GetAnimLocation().t;
        CryLogAlways("[CrysisCoop] NPC vehicle client tick name=%s mode=%u t=%.2f state=%s clip=%s phase=%.2f saw=%d inTrans=%d clipPlay=%d pos=%.2f,%.2f,%.2f anim=%.2f,%.2f,%.2f",
            GetEntity()->GetName(), unsigned(m_cliVehMode), elapsed, state, topClip, topPhase,
            m_cliVehSawTransition ? 1 : 0, inTransitionState ? 1 : 0, transClipPlaying ? 1 : 0,
            pos.x, pos.y, pos.z, anim.x, anim.y, anim.z);
    }

    const bool finished = elapsed >= 4.0f ||
        ((m_cliVehSawTransition || elapsed >= 0.45f) && reachedTarget);

    if (finished)
    {
        if (VehicleLogEnabled())
            CryLogAlways("[CrysisCoop] NPC vehicle client %s done name=%s seq=%u elapsed=%.2f sawTrans=%d state=%s clip=%s phase=%.2f pos=%.2f,%.2f,%.2f",
                m_cliVehMode == 1 ? "enter" : "exit", GetEntity()->GetName(), unsigned(m_cliVehSeq), elapsed,
                m_cliVehSawTransition ? 1 : 0, state, topClip, topPhase,
                GetEntity()->GetWorldPos().x, GetEntity()->GetWorldPos().y, GetEntity()->GetWorldPos().z);
        if (rules) rules->SendVehicleTransDone(GetEntityId(), m_cliVehSeq);
        if (m_cliVehMode == 2)
        {
            ClearClientVehicleTransition(false);
            return;
        }
        m_cliVehSentDone = true;
        m_cliVehDoneAt = now;
    }
}
