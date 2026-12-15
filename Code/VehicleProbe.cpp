#include "StdAfx.h"
#include "AIProbe.h"
#include "CoopCombat.h"
#include "CoopGame.h"
#include "CoopRules.h"
#include "Player.h"
#include "Weapon.h"
#include <ISound.h>
#include <algorithm>
#include <set>
#include "GameRules.h"
#include "GameActions.h"
#include <IActionMapManager.h>
#include <IVehicleSystem.h>
#include <IWeapon.h>
#include <ScriptHelpers.h>

namespace
{
constexpr TSynchedKey PhaseKey = 32023;
constexpr float PhaseSeconds = 8;
const char* const VehicleNames[] = {"LTV_Settlement", "Boat_Cove2"};
const char* const CrewNames[] = {"LTV_Settlement_Gunner", "Boat_Cove2_Gunner"};

IVehicle* Vehicle(IGameFramework* framework, int index)
{
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(VehicleNames[index]);
    return entity ? framework->GetIVehicleSystem()->GetVehicle(entity->GetId()) : nullptr;
}

IVehicleSeat* Seat(IVehicle* vehicle, bool driver)
{
    if (vehicle)
        for (int id = 1; id <= vehicle->GetLastSeatId(); ++id)
            if (IVehicleSeat* seat = vehicle->GetSeatById(id))
                if (driver ? seat->IsDriver() : strcmp(seat->GetSeatName(), "gunner") == 0) return seat;
    return nullptr;
}

void Check(bool passed, int role, int phase, const char* vehicle, const char* name)
{
    CryLogAlways("[CrysisCoop] VEHICLE check role=%d phase=%d vehicle=%s name=%s passed=%d", role, phase, vehicle, name, passed ? 1 : 0);
}

struct DifficultySink : ILoadConfigurationEntrySink
{
    void OnLoadConfigurationEntry(const char* key, const char* value, const char*) override
    {
        if (ICVar* var = gEnv->pConsole->GetCVar(key)) var->ForceSet(value);
    }
};
}

// Uses real vehicle seats, client fire input and the campaign NPC death path.
// Each client controls one vehicle; both inspect the replicated deaths of both crews.
void CAIProbe::UpdateVehicles(CCoopGame& game, float now, bool sample)
{
    auto* framework = game.GetIGameFramework();
    auto* rules = game.GetGameRules();
    CActor* pair[] = {rules->GetActorByChannelId(1), rules->GetActorByChannelId(2)};
    if (m_role == 0 && m_vehiclePhase == 10 && now - m_phaseStarted >= 4) { gEnv->pSystem->Quit(); return; }
    if (m_role == 0)
    {
        if (!pair[0] || !pair[1]) return;
        for (int index = 0; index < 2; ++index)
            if (IVehicle* vehicle = Vehicle(framework, index))
                if (IAIObject* ai = vehicle->GetEntity()->GetAI()) ai->Event(AIEVENT_DISABLE, nullptr);
    }
    if (m_role == 0 && m_vehicleStarted < 0)
    {
        if (game.Intro().BlocksGameplay() || pair[0]->GetSpectatorMode() || pair[1]->GetSpectatorMode() ||
            pair[0]->GetHealth() <= 0 || pair[1]->GetHealth() <= 0) return;
        for (int index = 0; index < 2; ++index)
        {
            IVehicle* vehicle = Vehicle(framework, index);
            IEntity* npc = gEnv->pEntitySystem->FindEntityByName(CrewNames[index]);
            if (!vehicle || !npc) return;
            vehicle->GetEntity()->Hide(false);
            npc->Hide(false);
            for (int id = 1; id <= vehicle->GetLastSeatId(); ++id)
                if (IVehicleSeat* seat = vehicle->GetSeatById(id))
                    if (seat->GetPassenger()) seat->Exit(false, true);
            Script::CallMethod(vehicle->GetEntity()->GetScriptTable(), "AIDriver", 0);
            IVehicleSeat* gunner = Seat(vehicle, false);
            Check(gunner && npc && gunner->Enter(npc->GetId(), false), 0, 0, VehicleNames[index], "CrewEntered");
            const Vec3 position = vehicle->GetEntity()->GetWorldPos();
            rules->MovePlayer(pair[index], position + Vec3(5, -6, 1), Ang3(ZERO));
            if (CNanoSuit* suit = static_cast<CPlayer*>(pair[index])->GetNanoSuit()) suit->SetInvulnerability(true);
        }
        m_vehicleStarted = now;
    }

    int phase = -1;
    if (m_role == 0)
    {
        phase = min(10, int((now - m_vehicleStarted) / PhaseSeconds));
        if (phase != m_vehiclePhase)
        {
            if (phase == 1)
                for (int index = 0; index < 2; ++index)
                    if (IEntity* npc = gEnv->pEntitySystem->FindEntityByName(CrewNames[index]))
                    {
                        HitInfo hit;
                        hit.shooterId = pair[index]->GetEntityId();
                        hit.targetId = npc->GetId();
                        hit.damage = 10000;
                        hit.type = rules->GetHitTypeId("bullet");
                        hit.pos = npc->GetWorldPos() + Vec3(0, 0, 1);
                        hit.dir = Vec3(0, 1, 0);
                        rules->ServerHit(hit);
                    }
            game.GetServerSynchedStorage()->SetGlobalValue(PhaseKey, phase);
        }
    }
    else
    {
        CPlayer* local = static_cast<CPlayer*>(framework->GetClientActor());
        if (!local) return;
        if (local->GetSpectatorMode()) { rules->ChangeSpectatorMode(local, 0, 0, true); return; }
        if (local->GetHealth() <= 0) return;
        if (!m_spawned)
        {
            m_spawned = true;
            CryLogAlways("[CrysisCoop] AI spawned role=%d channel=%u", m_role, local->GetChannelId());
        }
        framework->GetIActionMapManager()->Enable(false);
        auto* storage = game.GetSynchedStorage();
        if (!storage || !storage->GetGlobalValue(PhaseKey, phase)) return;
        if (m_viewActor != local->GetEntityId())
        {
            local->GetGameObject()->ReleaseView(local);
            if (local->GetGameObject()->CaptureView(this)) m_viewActor = local->GetEntityId();
        }
    }
    if (phase != m_vehiclePhase)
    {
        m_vehiclePhase = phase;
        m_phaseStarted = now;
        m_vehicleChecked = false;
        m_vehicleEntered = false;
        if (phase >= 2 && phase < 10)
        {
            const char* const files[] = {"config/diff_easy.cfg", "config/diff_normal.cfg", "config/diff_hard.cfg", "config/diff_bauer.cfg"};
            DifficultySink sink;
            gEnv->pSystem->LoadConfiguration(files[(phase - 2) / 2], &sink);
        }
        CryLogAlways("[CrysisCoop] VEHICLE phase role=%d phase=%d", m_role, phase);
    }
    const float elapsed = now - m_phaseStarted;
    // Let the normal game update enforce the co-op rule after each config
    // load before entering the new seat, as it does in a fresh game.
    if (m_role == 0 && phase >= 2 && phase < 10 && !m_vehicleEntered && elapsed >= 1)
    {
        m_vehicleEntered = true;
        for (int index = 0; index < 2; ++index)
            if (IVehicle* vehicle = Vehicle(framework, index))
            {
                if (IVehicleSeat* previous = vehicle->GetSeatForPassenger(pair[index]->GetEntityId())) previous->Exit(false, true);
                IVehicleSeat* seat = Seat(vehicle, (phase % 2) == 0);
                Check(seat && seat->Enter(pair[index]->GetEntityId(), false), 0, phase, VehicleNames[index], "PlayerEntered");
            }
    }
    if (m_role > 0 && phase >= 2 && phase < 10)
        if (IActor* local = framework->GetClientActor())
            if (IVehicle* vehicle = local->GetLinkedVehicle())
                framework->GetIVehicleSystem()->GetVehicleClient()->OnAction(vehicle, local->GetEntityId(), game.Actions().attack1,
                    elapsed >= 2 && elapsed < 7 ? eAAM_OnPress : eAAM_OnRelease, elapsed >= 2 && elapsed < 7 ? 1.0f : 0.0f);

    if (!m_vehicleChecked && elapsed >= 5)
    {
        m_vehicleChecked = true;
        for (int index = 0; index < 2; ++index)
        {
            IVehicle* vehicle = Vehicle(framework, index);
            IVehicleSeat* gunner = Seat(vehicle, false);
            IEntity* entity = gEnv->pEntitySystem->FindEntityByName(CrewNames[index]);
            IActor* crew = entity ? framework->GetIActorSystem()->GetActor(entity->GetId()) : nullptr;
            if (phase <= 1)
            {
                const bool dead = phase == 1;
                const bool articulated = entity && entity->GetPhysics() && entity->GetPhysics()->GetType() == PE_ARTICULATED;
                Check(crew && gunner && (dead ? crew->GetHealth() <= 0 && !crew->GetLinkedVehicle() &&
                    !entity->GetParent() && gunner->GetPassenger() == 0 && articulated :
                    crew->GetHealth() > 0 && crew->GetLinkedVehicle() == vehicle && gunner->GetPassenger() == entity->GetId()),
                    m_role, phase, VehicleNames[index], dead ? "CrewDead" : "CrewAlive");
                CryLogAlways("[CrysisCoop] VEHICLE crew role=%d phase=%d vehicle=%s health=%d linked=%d passenger=%u ragdoll=%d articulated=%d",
                    m_role, phase, VehicleNames[index], crew ? crew->GetHealth() : -1, crew && crew->GetLinkedVehicle() ? 1 : 0,
                    gunner ? gunner->GetPassenger() : 0, crew && static_cast<CPlayer*>(crew)->GetActorStats()->isRagDoll ? 1 : 0, articulated);
            }
            else if (phase < 10 && (m_role == 0 || m_role == index + 1))
            {
                IActor* player = m_role == 0 ? pair[index] : framework->GetClientActor();
                IItem* item = vehicle && vehicle->GetWeaponCount() ? framework->GetIItemSystem()->GetItem(vehicle->GetWeaponId(0)) : nullptr;
                IWeapon* weapon = item ? item->GetIWeapon() : nullptr;
                IFireMode* fire = weapon ? weapon->GetFireMode(weapon->GetCurrentFireMode()) : nullptr;
                const bool driver = (phase % 2) == 0;
                IVehicleSeat* seat = vehicle && player ? vehicle->GetSeatForPassenger(player->GetEntityId()) : nullptr;
                const EntityId current = vehicle && player ? vehicle->GetCurrentWeaponId(player->GetEntityId()) : 0;
                Check(seat && seat->IsDriver() == driver && (driver ? !current && fire && !fire->IsFiring() :
                    current && fire && fire->IsFiring() && item->GetOwnerId() == player->GetEntityId()),
                    m_role, phase, VehicleNames[index], driver ? "DriverBlocked" : "GunnerFires");
                Check(gEnv->pConsole->GetCVar("v_driverControlledMountedGuns")->GetIVal() == 0,
                    m_role, phase, VehicleNames[index], "DriverControlDisabled");
            }
        }
    }
    if (m_role > 0 && sample && elapsed >= 3 && elapsed <= 6 && !m_capturePath.empty() && gEnv->pRenderer)
    {
        string path;
        path.Format("%s/vehicle-phase%d-%04u.jpg", m_capturePath.c_str(), phase, ++m_captureFrame);
        gEnv->pRenderer->ScreenShot(path.c_str());
    }
    if ((phase == 10 && elapsed >= (m_role == 0 ? 4 : 1)) || now >= 160) gEnv->pSystem->Quit();
}

namespace
{
constexpr TSynchedKey TankGunPhaseKey = 32081;
constexpr TSynchedKey TankGunnerKey = 32082;
// Phase 1 is a short burst; phase 2 holds past the gun's 4 s overheat_time. Phase 3 checks.
constexpr float TankGunPhaseSeconds[] = {0.0f, 8.0f, 12.0f}, TankGunHoldTo[] = {0.0f, 5.0f, 9.0f};
constexpr float TankGunHoldFrom = 1.5f;
const char TankGunVehicle[] = "AB1_player_start_tank";

void TankGunCheck(bool passed, const char* name, int role)
{
    CryLogAlways("[CrysisCoop] TANKGUN check role=%d name=%s passed=%d", role, name, passed ? 1 : 0);
}

IVehicle* TankGunTank()
{
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(TankGunVehicle);
    return entity ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(entity->GetId()) : nullptr;
}

IVehicleSeat* TankGunSeat(IVehicle* vehicle, const char* name)
{
    if (vehicle)
        for (int id = 1; id <= vehicle->GetLastSeatId(); ++id)
            if (IVehicleSeat* seat = vehicle->GetSeatById(id))
                if (strcmp(seat->GetSeatName(), name) == 0) return seat;
    return nullptr;
}

IWeapon* TankGunWeapon(IVehicle* vehicle)
{
    for (int i = 0; vehicle && i < vehicle->GetWeaponCount(); ++i)
        if (IItem* item = g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(vehicle->GetWeaponId(i)))
            if (!strcmp(item->GetEntity()->GetClass()->GetName(), "VehicleUSMachinegun")) return item->GetIWeapon();
    return nullptr;
}

bool TankGunFiring(IWeapon* weapon)
{
    IFireMode* mode = weapon ? weapon->GetFireMode(weapon->GetCurrentFireMode()) : nullptr;
    return mode && mode->IsFiring();
}

// Counts the machine gun's shots on this peer and those landing while its rapid-fire
// loop is off (CRapid plays the loop while the fire mode reports firing).
struct TankGunShots : IWeaponEventListener
{
    IWeapon* weapon = nullptr;
    int shots = 0, silent = 0;
    void OnShoot(IWeapon* w, EntityId, EntityId, IEntityClass*, const Vec3&, const Vec3&, const Vec3&) override
    {
        ++shots;
        if (!TankGunFiring(w)) ++silent;
    }
    void OnStartFire(IWeapon*, EntityId) override {}
    void OnStopFire(IWeapon*, EntityId) override {}
    void OnStartReload(IWeapon*, EntityId, IEntityClass*) override {}
    void OnEndReload(IWeapon*, EntityId, IEntityClass*) override {}
    void OnOutOfAmmo(IWeapon*, IEntityClass*) override {}
    void OnReadyToFire(IWeapon*) override {}
    void OnPickedUp(IWeapon*, EntityId, bool) override {}
    void OnDropped(IWeapon*, EntityId) override {}
    void OnMelee(IWeapon*, EntityId) override {}
    void OnStartTargetting(IWeapon*) override {}
    void OnStopTargetting(IWeapon*) override {}
    void OnSelected(IWeapon*, bool) override {}
} s_tankGunShots;

// The machine gun's fire sounds on this peer: distinct loop and tail instances, and
// the most loops playing at once.
struct TankGunSounds
{
    std::set<tSoundID> loops, tails;
    int maxLoops = 0;
    void Sample(IWeapon* weapon)
    {
        IEntity* entity = weapon ? static_cast<CWeapon*>(weapon)->GetEntity() : nullptr;
        IEntitySoundProxy* proxy = entity ? static_cast<IEntitySoundProxy*>(entity->GetProxy(ENTITY_PROXY_SOUND)) : nullptr;
        if (!proxy) return;
        int playing = 0;
        for (uint32 i = 0; ISound* sound = proxy->GetSoundByIndex(i); ++i)
        {
            const char* name = sound->GetName();
            if (!name || !strstr(name, "machinegun")) continue;
            if (strstr(name, "_loop"))
            {
                loops.insert(sound->GetId());
                if (sound->IsPlaying() || sound->IsPlayingVirtual()) ++playing;
            }
            else if (strstr(name, "tail")) tails.insert(sound->GetId());
        }
        maxLoops = max(maxLoops, playing);
    }
    void Reset() { loops.clear(); tails.clear(); maxLoops = 0; }
} s_tankGunSounds;
}

// -coop_tankgunprobe (Onslaught, scripts/tank-gun-test.ps1): one player holds bursts on
// the start tank's machine gun while the other drives. On the other client the gunner's
// rapid-fire loop plays once per burst and stays on until the burst's last shot lands.
void CoopCombat::UpdateTankGunProbe(CCoopRules& rules)
{
    static const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_tankgunprobe");
    if (!arg) return;
    auto* game = static_cast<CCoopGame*>(g_pGame);
    auto* framework = game->GetIGameFramework();
    const float now = gEnv->pTimer->GetCurrTime();

    if (!gEnv->bServer)
    {
        IActor* local = framework->GetClientActor();
        auto* storage = game->GetSynchedStorage();
        if (!local || !storage) return;
        const int role = int(local->GetChannelId());
        int phase = 0, gunnerChannel = 0;
        storage->GetGlobalValue(TankGunPhaseKey, phase);
        storage->GetGlobalValue(TankGunnerKey, gunnerChannel);
        IVehicle* tank = TankGunTank();
        IWeapon* weapon = TankGunWeapon(tank);
        if (weapon && s_tankGunShots.weapon != weapon)
        {
            if (s_tankGunShots.weapon) s_tankGunShots.weapon->RemoveEventListener(&s_tankGunShots);
            weapon->AddEventListener(&s_tankGunShots, "TankGunProbe");
            s_tankGunShots.weapon = weapon;
        }
        const bool isGunner = role == gunnerChannel;
        static int lastPhase = 0;
        static float phaseAt = 0.0f;
        static bool pressed = false, released = false;
        if (phase != lastPhase)
        {
            if (lastPhase == 1 || lastPhase == 2)
            {
                const int loops = int(s_tankGunSounds.loops.size());
                CryLogAlways("[CrysisCoop] TANKGUN client role=%d phase=%d gunner=%d shots=%d silent=%d loops=%d maxLoops=%d tails=%d",
                    role, lastPhase, isGunner ? 1 : 0, s_tankGunShots.shots, s_tankGunShots.silent, loops, s_tankGunSounds.maxLoops,
                    int(s_tankGunSounds.tails.size()));
                const char* const names[][2] = {{}, {"GunnerFires", "ObserverLoopShortBurst"}, {"GunnerFiresOverheat", "ObserverLoopOverheat"}};
                // One shot may land as the loop starts.
                TankGunCheck(s_tankGunShots.shots >= 10 && (isGunner || (s_tankGunShots.silent <= 1 && loops == 1 &&
                    s_tankGunSounds.maxLoops == 1)), names[lastPhase][isGunner ? 0 : 1], role);
            }
            lastPhase = phase;
            phaseAt = now;
            pressed = released = false;
            s_tankGunShots.shots = s_tankGunShots.silent = 0;
            s_tankGunSounds.Reset();
            return;
        }
        if ((phase != 1 && phase != 2) || !tank) return;
        const float elapsed = now - phaseAt;
        s_tankGunSounds.Sample(weapon);
        if (isGunner && local->GetLinkedVehicle() == tank)
        {
            IVehicleClient* client = framework->GetIVehicleSystem()->GetVehicleClient();
            if (!pressed && elapsed >= TankGunHoldFrom)
            {
                pressed = true;
                client->OnAction(tank, local->GetEntityId(), g_pGame->Actions().attack1, eAAM_OnPress, 1.0f);
            }
            if (!released && elapsed >= TankGunHoldTo[phase])
            {
                released = true;
                client->OnAction(tank, local->GetEntityId(), g_pGame->Actions().attack1, eAAM_OnRelease, 0.0f);
            }
        }
        return;
    }

    auto* storage = game->GetServerSynchedStorage();
    if (!storage) return;
    std::vector<CPlayer*> players;
    IActorIteratorPtr it = framework->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = it->Next())
        if (actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode())
            players.push_back(static_cast<CPlayer*>(actor));
    std::sort(players.begin(), players.end(), [](CPlayer* a, CPlayer* b) { return a->GetChannelId() < b->GetChannelId(); });
    static int step = 0;
    static float stepAt = -1.0f;
    IVehicle* tank = TankGunTank();
    if (step == 0)
    {
        if (players.size() < 2 || game->Intro().BlocksGameplay() || !tank) { stepAt = -1.0f; return; }
        if (stepAt < 0.0f) stepAt = now;
        if (now - stepAt < 8.0f) return;
        for (CPlayer* player : players)
        {
            if (CNanoSuit* suit = player->GetNanoSuit()) suit->SetInvulnerability(true);
            if (IVehicle* vehicle = player->GetLinkedVehicle())
                if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(player->GetEntityId()))
                    seat->Exit(false, true);
        }
        stepAt = now;
        step = 1;
    }
    else if (step == 1 && now - stepAt >= 2.0f)
    {
        IVehicleSeat* gunner = TankGunSeat(tank, "gunner");
        IVehicleSeat* driver = TankGunSeat(tank, "driver");
        const bool seated = gunner && driver && players.size() >= 2 && gunner->Enter(players[1]->GetEntityId(), false) &&
            driver->Enter(players[0]->GetEntityId(), false);
        TankGunCheck(seated, "Seated", 0);
        storage->SetGlobalValue(TankGunnerKey, players.size() >= 2 ? int(players[1]->GetChannelId()) : 0);
        stepAt = now;
        step = 2;
    }
    else if (step >= 2 && step <= 4 && now - stepAt >= (step == 2 ? 3.0f : TankGunPhaseSeconds[step - 2]))
    {
        storage->SetGlobalValue(TankGunPhaseKey, step - 1);
        stepAt = now;
        ++step;
    }
    else if (step == 5 && now - stepAt >= 3.0f)
    {
        CryLogAlways("[CrysisCoop] TANKGUN server done");
        step = 6;
    }
}
