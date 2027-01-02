#include "StdAfx.h"
#include "SplitTurret.h"
#include "SplitScreen.h"
#include "SplitControls.h"
#include "SplitTest.h"
#include "CoopCombat.h"
#include "Game.h"
#include "GameCVars.h"
#include "Player.h"
#include "Weapon.h"
#include "HUD/HUD.h"
#include <IVehicleSystem.h>
#include <IViewSystem.h>
#include <IMovementController.h>
#include <map>

using namespace SplitTurret;

namespace
{
// What the game's own files say about the five vehicles whose driver also has the turret (speeds in degrees).
struct Kind
{
    const char* name;
    const char* yaw; const char* pitch;        // the parts that turn
    const char* eye;                           // where the gunner looks from
    float yawSpeed, pitchSpeed, yawGain, pitchGain;   // gain: how fast it picks up speed, 0 = at once
    float low, high;
    Vec3 seat;                                 // the driver's view from the hull; zero = the driver's own eyes
    float back, up;                            // the view from outside
};
const Kind kKinds[] =
{
    { "US_tank",       "turret",       "cannon_base", "cannonViewPos", 39, 32, 120, 100, -5, 35, Vec3(-0.7f, 2.4f, 1.8f),   7.0f, 2.7f },
    { "Asian_tank",    "turret",       "cannon_base", "cannonViewPos", 37, 31, 115, 85,  -5, 35, Vec3(-0.7f, 2.4f, 1.8f),   7.0f, 2.7f },
    { "US_apc",        "turret",       "cannon_base", "cannonViewPos", 28, 28, 90, 80,   -5, 25, Vec3(-0.7f, 3.05f, 2.25f), 6.5f, 2.5f },
    { "Asian_apc",     "turret",       "cannon_base", "cannonViewPos", 28, 28, 90, 80,   -5, 25, Vec3(-0.7f, 3.05f, 2.25f), 6.5f, 2.5f },
    { "US_hovercraft", "shitenTurret", "shiten",      "driverEyePos",  130, 60, 0, 0,    -15, 60, Vec3(0, 0, 0),             7.0f, 1.9f },
};

float Wrap(float angle) { while (angle > gf_PI) angle -= gf_PI2; while (angle < -gf_PI) angle += gf_PI2; return angle; }
float Within(float value, float low, float high) { return value < low ? low : value > high ? high : value; }
Vec3 Direction(float yaw, float pitch) { return Vec3(-sinf(yaw) * cosf(pitch), cosf(yaw) * cosf(pitch), sinf(pitch)); }
Quat Turned(float yaw, float pitch) { return Quat::CreateRotationZ(yaw) * Quat::CreateRotationX(pitch); }

struct Axis
{
    float at = 0, want = 0, speed = 0;
    // The turret follows where the player wants it, at the speed and with the weight that it has in the game.
    void Follow(float top, float gain, float time, bool round)
    {
        if (time <= 0) return;
        const float off = round ? Wrap(want - at) : want - at;
        float next = Within(off / time, -top, top);
        if (gain > 0)
        {
            // Slow enough to stop where it should.
            const float stop = sqrtf(2 * gain * fabsf(off));
            next = Within(next, -stop, stop);
            next = Within(next, speed - gain * time, speed + gain * time);
        }
        speed = next;
        at += fabsf(speed * time) >= fabsf(off) && speed * off > 0 ? off : speed * time;
        if (round) at = Wrap(at);
    }
};

struct Gun { EntityId id; bool second; IWeaponFiringLocator* own; };
struct Turret
{
    const Kind* kind = nullptr;
    EntityId aims = 0, drives = 0;             // both 0: nothing is split
    std::vector<Gun> guns;
    Axis yaw, pitch;
    float since = 0, nextClaim = 0;
    bool heard = false;                        // the gunner's own window has told where it aims
};
std::map<EntityId, Turret> g_turrets;          // by vehicle

// This window's player.
struct Mine
{
    ERole role = Role_None;
    float yaw = 0, pitch = 0, looked = 0;      // the driver's own look, from the hull
    Vec3 eye = Vec3(ZERO), look = Vec3(0, 1, 0);
    float ahead = 0;                           // from the eye to the vehicle's front edge, seen from outside
    bool seen = false;
    string hint;
    float hintSince = -100;
} g_mine;

IVehicle* VehicleOf(EntityId id) { return g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(id); }
IActor* ActorOf(EntityId id) { return id ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id) : nullptr; }
CWeapon* WeaponOf(EntityId id)
{
    IItem* item = g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(id);
    return item && item->GetIWeapon() ? static_cast<CWeapon*>(item->GetIWeapon()) : nullptr;
}
bool IsMine(EntityId player)
{
    IActor* actor = gEnv->bClient ? g_pGame->GetIGameFramework()->GetClientActor() : nullptr;
    return actor && player && actor->GetEntityId() == player;
}
Turret* Of(EntityId player, EntityId* vehicle = nullptr)
{
    if (!player) return nullptr;
    for (auto& entry : g_turrets)
        if (entry.second.aims && (entry.second.aims == player || entry.second.drives == player))
        {
            if (vehicle) *vehicle = entry.first;
            return &entry.second;
        }
    return nullptr;
}

const Kind* KindOf(IVehicle* vehicle)
{
    const char* name = vehicle->GetEntity()->GetClass()->GetName();
    for (const Kind& kind : kKinds) if (!strcmp(name, kind.name)) return &kind;
    return nullptr;
}

// A muzzle of the vehicle: the rockets leave their two tubes in turn.
const char* Muzzle(IVehicle* vehicle, IItem* item, const IFireMode* mode)
{
    const char* name = item->GetEntity()->GetClass()->GetName();
    if (strstr(name, "Rocket"))
    {
        const int left = mode && mode->GetAmmoType() ? vehicle->GetAmmoCount(mode->GetAmmoType()) : 0;
        return left & 1 ? "rocketOut2" : "rocketOut1";
    }
    return strstr(name, "Coax") ? "coaxOut" : strstr(name, "Hover") ? "shitenOutPos" : "cannonOut";
}

// Where the guns shoot from and to while a player in another seat has them. The game's own (the seat action, of the driver's seat) knows only the driver.
struct Locator : IWeaponFiringLocator
{
    static Turret* Find(EntityId weapon, IVehicle*& vehicle)
    {
        for (auto& entry : g_turrets)
            for (const Gun& gun : entry.second.guns)
                if (gun.id == weapon && (vehicle = VehicleOf(entry.first)) != nullptr) return &entry.second;
        return nullptr;
    }
    static Vec3 Barrel(IVehicle* vehicle, const Turret& turret) { return vehicle->GetEntity()->GetWorldRotation() * Direction(turret.yaw.at, turret.pitch.at); }

    bool GetProbableHit(EntityId weapon, const IFireMode*, Vec3& hit) override
    {
        IVehicle* vehicle = nullptr;
        Turret* turret = Find(weapon, vehicle);
        if (!turret || !IsMine(turret->aims) || !g_mine.seen) return false;
        IPhysicalEntity* skip[12] = {};
        const int skips = max(0, vehicle->GetSkipEntities(skip, 12));
        const Vec3 from = g_mine.eye + g_mine.look * g_mine.ahead, way = g_mine.look * 1500.0f;
        const int flags = (geom_colltype_ray | geom_colltype13) << rwi_colltype_bit | rwi_colltype_any | rwi_force_pierceable_noncoll | rwi_ignore_solid_back_faces | 8;
        ray_hit ray;
        hit = gEnv->pPhysicalWorld->RayWorldIntersection(from, way, ent_all, flags, &ray, 1, skip, skips) ? ray.pt : from + way;
        return true;
    }
    bool GetFiringPos(EntityId weapon, const IFireMode* mode, Vec3& pos) override
    {
        IVehicle* vehicle = nullptr;
        Turret* turret = Find(weapon, vehicle);
        IItem* item = turret ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(weapon) : nullptr;
        IVehicleHelper* muzzle = item ? vehicle->GetHelper(Muzzle(vehicle, item, mode)) : nullptr;
        if (!muzzle) return false;
        muzzle->Invalidate();
        pos = muzzle->GetWorldTM().GetTranslation();
        return true;
    }
    bool GetFiringDir(EntityId weapon, const IFireMode*, Vec3& dir, const Vec3& hit, const Vec3& from) override
    {
        IVehicle* vehicle = nullptr;
        Turret* turret = Find(weapon, vehicle);
        if (!turret) return false;
        const Vec3 barrel = Barrel(vehicle, *turret);
        dir = (hit - from).GetNormalizedSafe(barrel);
        // Something right in front of the muzzle: never out of the side of the barrel.
        if (hit.IsZero() || dir.Dot(barrel) < 0.87f) dir = barrel;
        return true;
    }
    bool GetActualWeaponDir(EntityId weapon, const IFireMode*, Vec3& dir, const Vec3&, const Vec3&) override
    {
        IVehicle* vehicle = nullptr;
        Turret* turret = Find(weapon, vehicle);
        if (turret) dir = Barrel(vehicle, *turret);
        return turret != nullptr;
    }
    bool GetFiringVelocity(EntityId weapon, const IFireMode*, Vec3& velocity, const Vec3&) override
    {
        IVehicle* vehicle = nullptr;
        if (!Find(weapon, vehicle)) return false;
        pe_status_dynamics moving;
        IPhysicalEntity* body = vehicle->GetEntity()->GetPhysics();
        velocity = body && body->GetStatus(&moving) ? moving.v : Vec3(ZERO);
        return true;
    }
    void WeaponReleased() override {}
} g_locator;

// Who aims: the living player in the first seat behind the driver's. Not with a soldier of the game at the wheel.
void Deal(IVehicle* vehicle, EntityId& aims, EntityId& drives)
{
    aims = drives = 0;
    if (vehicle->IsDestroyed() || vehicle->GetEntity()->IsHidden()) return;
    for (TVehicleSeatId id = 1; id <= vehicle->GetLastSeatId(); ++id)
    {
        IVehicleSeat* seat = vehicle->GetSeatById(id);
        const EntityId sits = seat ? seat->GetPassenger() : 0;
        IActor* actor = ActorOf(sits);
        if (!actor) continue;
        if (seat->IsDriver())
        {
            if (!actor->IsPlayer()) { aims = drives = 0; return; }
            drives = sits;
        }
        else if (!aims && actor->IsPlayer() && actor->GetHealth() > 0) aims = sits;
    }
    if (!aims) drives = 0;
}

void ReadAngles(IVehicle* vehicle, const Kind& kind, float& yaw, float& pitch)
{
    IVehiclePart* turret = vehicle->GetPart(kind.yaw);
    IVehiclePart* barrel = vehicle->GetPart(kind.pitch);
    if (turret) { const Matrix34& tm = turret->GetLocalBaseTM(); yaw = atan2f(-tm.m01, tm.m11); }
    if (barrel) { const Matrix34& tm = barrel->GetLocalBaseTM(); pitch = asinf(Within(tm.m21, -1, 1)); }
}
void WriteAngles(IVehicle* vehicle, const Turret& turret)
{
    IVehiclePart* base = vehicle->GetPart(turret.kind->yaw);
    IVehiclePart* barrel = vehicle->GetPart(turret.kind->pitch);
    if (base)
    {
        Matrix34 tm(Matrix33::CreateRotationZ(turret.yaw.at));
        tm.SetTranslation(base->GetLocalBaseTM().GetTranslation());
        base->SetLocalBaseTM(tm);
    }
    if (barrel)
    {
        Matrix34 tm(Matrix33::CreateRotationX(turret.pitch.at));
        tm.SetTranslation(barrel->GetLocalBaseTM().GetTranslation());
        barrel->SetLocalBaseTM(tm);
    }
}

// The barrel is a solid part of the vehicle: turned into a wall it pushes the whole tank away. In the tunnel where the tank chapter
// begins, half a turn of the gunner's stick put the hull across the track, where it could not drive any more (test197, test198).
// The seat action of the game that we stand in for is the driver's. So the turret stops in front of what stands fast and of other vehicles.
struct Reach
{
    Vec3 axis, pivot, barrel;                  // in the vehicle: where the turret turns, the barrel's joint from there and the barrel itself, both at rest
    float length = 0;
    IPhysicalEntity* skip[12];
    int skips = 0;
    Matrix34 world;

    bool Read(IVehicle* vehicle, const Turret& turret)
    {
        IVehiclePart* base = vehicle->GetPart(turret.kind->yaw);
        IVehiclePart* part = vehicle->GetPart(turret.kind->pitch);
        IVehicleHelper* muzzle = vehicle->GetHelper("cannonOut");
        if (!muzzle) muzzle = vehicle->GetHelper("shitenOutPos");
        if (!base || !part || !muzzle) return false;
        float yaw = 0, pitch = 0;
        ReadAngles(vehicle, *turret.kind, yaw, pitch);
        world = vehicle->GetEntity()->GetWorldTM();
        const Matrix34 home = world.GetInverted();
        muzzle->Invalidate();
        axis = home.TransformPoint(base->GetWorldTM().GetTranslation());
        const Vec3 joint = home.TransformPoint(part->GetWorldTM().GetTranslation());
        pivot = Turned(-yaw, 0) * (joint - axis);
        barrel = Turned(yaw, pitch).GetInverted() * (home.TransformPoint(muzzle->GetWorldTM().GetTranslation()) - joint);
        length = barrel.GetLength();
        for (IPhysicalEntity*& entity : skip) entity = nullptr;
        skips = max(0, vehicle->GetSkipEntities(skip, 12));
        return length > 0.5f && length < 15;
    }
    // How much of the barrel is free there, its two sides looked at.
    float Free(float yaw, float pitch)
    {
        const Quat turn = Turned(yaw, pitch);
        const Vec3 joint = axis + Turned(yaw, 0) * pivot, way = turn * barrel * ((length + 0.3f) / length), side = turn * Vec3(0.2f, 0, 0);
        const int flags = ((geom_colltype0 | geom_colltype_vehicle) << rwi_colltype_bit) | rwi_colltype_any | rwi_ignore_noncolliding | 8;
        float free = length + 0.3f;
        for (int i = -1; i <= 1; i += 2)
        {
            ray_hit ray;
            const Vec3 from = world.TransformPoint(joint + side * float(i));
            if (!gEnv->pPhysicalWorld->RayWorldIntersection(from, world.TransformVector(way), ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, flags, &ray, 1, skip, skips)) continue;
            // A barrel or a crate gives way.
            pe_status_dynamics body;
            if (ray.pCollider && ray.pCollider->GetType() != PE_STATIC && ray.pCollider->GetStatus(&body) && body.mass > 0 && body.mass < 3000) continue;
            free = min(free, ray.dist);
        }
        return free;
    }
};
// Takes back what would turn the barrel into something, or further into it: out of it is always possible.
void StopAtWalls(IVehicle* vehicle, Turret& turret, float yaw, float pitch)
{
    if (turret.yaw.at == yaw && turret.pitch.at == pitch) return;
    Reach reach;
    if (!reach.Read(vehicle, turret)) return;
    const float whole = reach.length + 0.3f, wanted = reach.Free(turret.yaw.at, turret.pitch.at);
    if (wanted >= whole) return;
    const float before = reach.Free(yaw, pitch);
    if (wanted >= before) return;
    const float turned = reach.Free(turret.yaw.at, pitch), lifted = reach.Free(yaw, turret.pitch.at);
    const bool keepYaw = turned >= before, keepPitch = !keepYaw && lifted >= before;
    if (!keepYaw) { turret.yaw.at = yaw; turret.yaw.speed = 0; }
    if (!keepPitch) { turret.pitch.at = pitch; turret.pitch.speed = 0; }
    static float s_told = -100;
    const float now = SplitScreen::Seconds();
    if (now - s_told < 5 && now >= s_told) return;
    s_told = now;
    CryLogAlways("[SplitScreen] TURRET of %s stops at a wall: %.1f of %.1f m free, yaw %.0f", vehicle->GetEntity()->GetName(), wanted, whole, RAD2DEG(yaw));
}

// Whoever was dropped from the game with a gun in hand is gone before they could let go of it (CItem::StopUse asks them): then
// nobody could ever use it again, because the game gives a gun only to the next one when it is free.
void Release(CWeapon* weapon, EntityId owner)
{
    if (!owner) return;
    weapon->StopUse(owner);
    if (weapon->GetOwnerId() == owner && !ActorOf(owner)) weapon->SetOwnerId(0);
}

// The guns of the driver's seat go to the gunner. Said again each frame: somebody who sits down at the wheel takes the sights back.
void Claim(IVehicle* vehicle, Turret& turret, float now)
{
    const bool again = now >= turret.nextClaim;
    for (Gun& gun : turret.guns)
    {
        CWeapon* weapon = WeaponOf(gun.id);
        if (!weapon) continue;
        if (weapon->GetOwnerId() != turret.aims && again)
        {
            turret.nextClaim = now + 0.5f;
            weapon->StopFire();
            Release(weapon, weapon->GetOwnerId());
            weapon->StartUse(turret.aims);
        }
        if (weapon->GetFiringLocator() != &g_locator)
        {
            gun.own = weapon->GetFiringLocator();
            weapon->SetFiringLocator(&g_locator);
        }
        // With nobody at the wheel the game does not move the gun along with its turret.
        if (!turret.drives)
            if (IVehiclePart* part = vehicle->GetWeaponParentPart(gun.id)) weapon->GetEntity()->SetWorldTM(part->GetWorldTM());
    }
}
void GiveBack(IVehicle* vehicle, Turret& turret)
{
    for (const Gun& gun : turret.guns)
    {
        CWeapon* weapon = WeaponOf(gun.id);
        if (!weapon) continue;
        weapon->StopFire();
        if (weapon->GetFiringLocator() == &g_locator) weapon->SetFiringLocator(gun.own);
        if (weapon->GetOwnerId() == turret.aims) Release(weapon, turret.aims);
        IVehicleSeat* seat = vehicle->GetWeaponParentSeat(gun.id);
        const EntityId sits = seat ? seat->GetPassenger() : 0;
        if (!vehicle->IsDestroyed() && ActorOf(sits) && !weapon->GetOwnerId()) weapon->StartUse(sits);
    }
    turret.guns.clear();
}

void Tell(ERole role, IVehicle* vehicle, EntityId aims, EntityId drives)
{
    const ERole before = g_mine.role;
    g_mine.role = role;
    if (role == before) return;
    g_mine.yaw = g_mine.pitch = 0;
    g_mine.looked = 0;
    g_mine.seen = false;
    g_mine.hint = "";
    const bool pad = SplitScreen::PadPlayer();
    auto name = [](EntityId id) { IEntity* entity = gEnv->pEntitySystem->GetEntity(id); return string(entity ? SplitScreen::EntityName(entity->GetName()) : ""); };
    if (role == Role_Drives) g_mine.hint.Format("YOU DRIVE, %s HAS THE TURRET", name(aims).c_str());
    else if (role == Role_Aims)
    {
        bool rockets = false, coax = false;
        for (int i = 0; i < vehicle->GetWeaponCount(); ++i)
            if (IItem* item = g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(vehicle->GetWeaponId(i)))
            {
                const char* gun = item->GetEntity()->GetClass()->GetName();
                if (strstr(gun, "Rocket")) rockets = true;
                if (strstr(gun, "Coax")) coax = true;
            }
        const string fire = pad ? SplitControls::VehicleWord(SplitPads::F_VFire) : "LEFT MOUSE", second = pad ? SplitControls::VehicleWord(SplitPads::F_VAim) : "RIGHT MOUSE";
        g_mine.hint = "YOU HAVE THE TURRET:  " + fire + (rockets || coax ? "  CANNON" : "  FIRE");
        if (rockets || coax) g_mine.hint += "    " + second + (rockets ? "  ROCKETS" : "  MACHINE GUN");
    }
    // Both parts again: only worth a word to somebody who still sits there.
    else if (vehicle && before == Role_Drives && !vehicle->IsDestroyed()) g_mine.hint = "YOU DRIVE AND HAVE THE TURRET";
    g_mine.hintSince = SplitScreen::Seconds();
    IActor* actor = g_pGame->GetIGameFramework()->GetClientActor();
    if (actor && g_pGame->GetHUD() && vehicle) g_pGame->GetHUD()->OnToggleThirdPerson(actor, actor->IsThirdPerson());
}

// For the test lines: shots of the turrets' guns, as this machine saw them.
struct Shots : IWeaponEventListener
{
    std::map<EntityId, int> count;
    static EntityId Id(IWeapon* weapon) { return static_cast<CWeapon*>(weapon)->GetEntityId(); }
    void Watch(CWeapon* weapon)
    {
        weapon->RemoveEventListener(this);
        weapon->AddEventListener(this, "SplitTurret");
    }
    void OnShoot(IWeapon* weapon, EntityId, EntityId, IEntityClass*, const Vec3&, const Vec3&, const Vec3&) override { ++count[Id(weapon)]; }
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
} g_shots;

// The vehicle's own IsPlayerPassenger only knows this machine's player: the server has none.
bool HasPlayer(IVehicle* vehicle)
{
    for (TVehicleSeatId id = 1; id <= vehicle->GetLastSeatId(); ++id)
    {
        IVehicleSeat* seat = vehicle->GetSeatById(id);
        IActor* actor = seat ? ActorOf(seat->GetPassenger()) : nullptr;
        if (actor && actor->IsPlayer()) return true;
    }
    return false;
}

void Log(IVehicle* vehicle, const Kind& kind, const Turret* turret)
{
    string guns;
    for (int i = 0; i < vehicle->GetWeaponCount(); ++i)
    {
        const EntityId id = vehicle->GetWeaponId(i);
        IVehicleSeat* seat = vehicle->GetWeaponParentSeat(id);
        CWeapon* weapon = seat && seat->IsDriver() ? WeaponOf(id) : nullptr;
        if (!weapon) continue;
        IEntity* owner = gEnv->pEntitySystem->GetEntity(weapon->GetOwnerId());
        IFireMode* mode = weapon->GetFireMode(weapon->GetCurrentFireMode());
        string gun;
        g_shots.Watch(weapon);
        gun.Format(" %s:%s:%d:%d:%d", weapon->GetEntity()->GetClass()->GetName(), owner ? owner->GetName() : "none",
            mode && mode->GetAmmoType() ? vehicle->GetAmmoCount(mode->GetAmmoType()) : -1, mode && mode->IsFiring() ? 1 : 0, g_shots.count[id]);
        guns += gun;
    }
    auto name = [](EntityId id) { IEntity* entity = gEnv->pEntitySystem->GetEntity(id); return entity ? entity->GetName() : "none"; };
    float yaw = 0, pitch = 0;
    ReadAngles(vehicle, kind, yaw, pitch);
    const float hull = Ang3(vehicle->GetEntity()->GetWorldRotation()).z;
    const Vec3 at = vehicle->GetEntity()->GetWorldPos();
    const Vec3 look = g_mine.role != Role_None ? g_mine.look : Vec3(ZERO);
    CryLogAlways("[SplitTest] TURRET id=%u class=%s aims=%s drives=%s yaw=%.1f pitch=%.1f hull=%.1f pos=%.1f,%.1f role=%d look=%.1f,%.1f guns=%s", unsigned(vehicle->GetEntityId()), kind.name,
        turret ? name(turret->aims) : "none", turret ? name(turret->drives) : "none", RAD2DEG(yaw), RAD2DEG(pitch), RAD2DEG(hull), at.x, at.y, int(g_mine.role),
        RAD2DEG(atan2f(-look.x, look.y)), RAD2DEG(asinf(Within(look.z, -1, 1))), guns.c_str());
}
}

SplitTurret::ERole SplitTurret::RoleOf(EntityId player)
{
    const Turret* turret = Of(player);
    return !turret ? Role_None : turret->aims == player ? Role_Aims : Role_Drives;
}

void SplitTurret::Reset()
{
    g_turrets.clear();
    g_mine = Mine();
}

void SplitTurret::Update()
{
    if (!CoopCombat::Active()) { Reset(); return; }
    const float now = SplitScreen::Seconds(), time = min(0.1f, gEnv->pTimer->GetFrameTime());
    static float s_log = 0;
    const bool log = SplitTest::Enabled() && (now >= s_log || now < s_log - 5);
    if (log) s_log = now + 0.5f;

    std::map<EntityId, Turret> kept;
    ERole mine = Role_None;
    IVehicle* mineIn = nullptr;
    EntityId mineAims = 0, mineDrives = 0;
    IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
    while (IVehicle* vehicle = vehicles->Next())
    {
        const Kind* kind = vehicle->GetEntity() ? KindOf(vehicle) : nullptr;
        if (!kind) continue;
        const EntityId id = vehicle->GetEntityId();
        EntityId aims = 0, drives = 0;
        Deal(vehicle, aims, drives);
        auto found = g_turrets.find(id);
        if (found != g_turrets.end() && found->second.aims != aims)
        {
            GiveBack(vehicle, found->second);
            CryLogAlways("[SplitScreen] TURRET of %s is given back", vehicle->GetEntity()->GetName());
            g_turrets.erase(found);
            found = g_turrets.end();
        }
        if (aims)
        {
            if (found == g_turrets.end())
            {
                Turret turret;
                turret.kind = kind;
                turret.aims = aims;
                turret.since = now;
                ReadAngles(vehicle, *kind, turret.yaw.at, turret.pitch.at);
                turret.yaw.want = turret.yaw.at;
                turret.pitch.want = turret.pitch.at;
                for (int i = 0; i < vehicle->GetWeaponCount(); ++i)
                {
                    const EntityId weapon = vehicle->GetWeaponId(i);
                    IVehicleSeat* seat = vehicle->GetWeaponParentSeat(weapon);
                    CWeapon* gun = seat && seat->IsDriver() ? WeaponOf(weapon) : nullptr;
                    if (!gun) continue;
                    const char* name = gun->GetEntity()->GetClass()->GetName();
                    const Gun entry = { weapon, strstr(name, "Coax") || strstr(name, "Rocket"), nullptr };
                    turret.guns.push_back(entry);
                }
                found = g_turrets.insert(std::make_pair(id, turret)).first;
                IEntity* who = gEnv->pEntitySystem->GetEntity(aims);
                CryLogAlways("[SplitScreen] TURRET of %s goes to %s, guns=%d", vehicle->GetEntity()->GetName(), who ? who->GetName() : "?", int(turret.guns.size()));
            }
            Turret& turret = found->second;
            turret.drives = drives;
            Claim(vehicle, turret, now);
            const float slow = 1 - min(0.9f, 2 * max(0.0f, vehicle->GetDamageRatio() - 0.75f));   // a badly damaged one turns slowly, as in the game
            if (IsMine(aims))
            {
                const float yawBefore = turret.yaw.at, pitchBefore = turret.pitch.at;
                turret.yaw.Follow(DEG2RAD(kind->yawSpeed) * slow, 2 * DEG2RAD(kind->yawGain), time, true);
                turret.pitch.Follow(DEG2RAD(kind->pitchSpeed) * slow, 2 * DEG2RAD(kind->pitchGain), time, false);
                StopAtWalls(vehicle, turret, yawBefore, pitchBefore);
                // Twice the game's acceleration, because here the view hangs on it. Lets the stick run ahead of the turret a little only, so that it stops with the stick.
                const float lead = DEG2RAD(3.3f);
                turret.yaw.want = Wrap(turret.yaw.at + Within(Wrap(turret.yaw.want - turret.yaw.at), -lead, lead));
                turret.pitch.want = turret.pitch.at + Within(turret.pitch.want - turret.pitch.at, -lead, lead);
            }
            else if (turret.heard)
            {
                // What comes over the net arrives in steps: caught up with smoothly, never much faster than it can turn.
                const float catchUp = min(1.0f, 12 * time), yawMost = DEG2RAD(kind->yawSpeed) * 3 * time, pitchMost = DEG2RAD(kind->pitchSpeed) * 3 * time;
                turret.yaw.at = Wrap(turret.yaw.at + Within(Wrap(turret.yaw.want - turret.yaw.at) * catchUp, -yawMost, yawMost));
                turret.pitch.at += Within((turret.pitch.want - turret.pitch.at) * catchUp, -pitchMost, pitchMost);
            }
            WriteAngles(vehicle, turret);
            kept.insert(*found);
            if (IsMine(aims) || IsMine(drives))
            {
                mine = IsMine(aims) ? Role_Aims : Role_Drives;
                mineIn = vehicle;
                mineAims = aims;
                mineDrives = drives;
            }
        }
        if (log && (aims || HasPlayer(vehicle))) Log(vehicle, *kind, aims ? &kept.find(id)->second : nullptr);
    }
    g_turrets.swap(kept);   // a vehicle that is gone took its guns with it
    if (!gEnv->bClient) return;
    IActor* actor = g_pGame->GetIGameFramework()->GetClientActor();
    if (!mineIn && actor) mineIn = actor->GetLinkedVehicle();
    Tell(mine, mineIn, mineAims, mineDrives);
    // The driver's look goes back to the front by itself once the vehicle is on its way and the stick was left alone for a while.
    if (mine == Role_Drives && now - g_mine.looked > 4 && mineIn->GetStatus().speed > 3)
    {
        const float ease = min(1.0f, 2.5f * time);
        g_mine.yaw -= g_mine.yaw * ease;
        g_mine.pitch -= g_mine.pitch * ease;
    }
}

// The engine puts whoever owns a fixed gun and sits in no vehicle right beside the gun (CItem::UpdateMounted): in one frame the gunner
// who had just got out was back in or under the tank (test194, test196). So the guns go back before they are out.
void SplitTurret::Left(EntityId player)
{
    for (auto it = g_turrets.begin(); it != g_turrets.end(); ++it)
    {
        if (!player || it->second.aims != player) continue;
        if (IVehicle* vehicle = VehicleOf(it->first))
        {
            GiveBack(vehicle, it->second);
            CryLogAlways("[SplitScreen] TURRET of %s is given back, %s gets out", vehicle->GetEntity()->GetName(), ActorOf(player) ? ActorOf(player)->GetEntity()->GetName() : "?");
        }
        g_turrets.erase(it);
        return;
    }
}

void SplitTurret::Apply()
{
    for (auto& entry : g_turrets)
        if (IVehicle* vehicle = VehicleOf(entry.first)) WriteAngles(vehicle, entry.second);
}

void SplitTurret::Action(IVehicle* vehicle, int action, int mode, float value, EntityId player)
{
    EntityId id = 0;
    Turret* turret = Of(player, &id);
    if (!turret || id != vehicle->GetEntityId() || !IsMine(player)) { vehicle->OnAction(action, mode, value, player); return; }
    const bool aims = turret->aims == player;
    switch (action)
    {
    case eVAI_RotateYaw:
    case eVAI_RotatePitch:
    {
        // A stick at its end gives about 750 a second: a little more than the turret can do. The mouse gives its steps.
        const bool yaw = action == eVAI_RotateYaw;
        if (aims)
        {
            const float top = yaw ? turret->kind->yawSpeed : turret->kind->pitchSpeed;
            const float turn = -value * DEG2RAD(Within(top / 600, 0.06f, 0.18f));
            if (yaw) turret->yaw.want = Wrap(turret->yaw.want + turn);
            else
            {
                turret->pitch.want = Within(turret->pitch.want + turn, DEG2RAD(turret->kind->low), DEG2RAD(turret->kind->high));
            }
        }
        else
        {
            const float turn = -value * DEG2RAD(0.16f);
            if (yaw) g_mine.yaw = Wrap(g_mine.yaw + turn);
            else g_mine.pitch = Within(g_mine.pitch + turn, DEG2RAD(-45.0f), DEG2RAD(40.0f));
            if (value) g_mine.looked = SplitScreen::Seconds();
        }
        return;
    }
    case eVAI_Attack1:
    case eVAI_Attack2:
        if (!aims) return;
        for (const Gun& gun : turret->guns)
        {
            CWeapon* weapon = gun.second == (action == eVAI_Attack2) ? WeaponOf(gun.id) : nullptr;
            if (!weapon || weapon->GetOwnerId() != player) continue;
            if (mode == eAAM_OnPress) weapon->StartFire();
            else if (mode == eAAM_OnRelease) weapon->StopFire();
        }
        return;
    case eVAI_FireMode:
        return;
    default:
        vehicle->OnAction(action, mode, value, player);
    }
}

void SplitTurret::View(SViewParams& view, CPlayer& player)
{
    Apply();
    EntityId id = 0;
    const EntityId self = player.GetEntityId();
    Turret* turret = IsMine(self) ? Of(self, &id) : nullptr;
    IVehicle* vehicle = turret ? VehicleOf(id) : nullptr;
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(self) : nullptr;
    if (!seat) { g_mine.seen = false; return; }
    const bool aims = turret->aims == self;
    const Kind& kind = *turret->kind;
    IVehicleView* own = seat->GetView(seat->GetCurrentView());
    const bool outside = own && own->IsThirdPerson();
    const Matrix34& hull = vehicle->GetEntity()->GetWorldTM();
    const Quat turned = vehicle->GetEntity()->GetWorldRotation();
    g_mine.ahead = 0;
    if (!outside)
    {
        view.rotation = turned * (aims ? Turned(turret->yaw.at, turret->pitch.at) : Turned(g_mine.yaw, g_mine.pitch));
        IVehicleHelper* eye = aims ? vehicle->GetHelper(kind.eye) : nullptr;
        if (eye)
        {
            eye->Invalidate();
            view.position = eye->GetWorldTM().GetTranslation();
        }
        else if (!aims) view.position = kind.seat.IsZero() ? player.GetEntity()->GetWorldTM() * (player.GetLocalEyePos() + Vec3(0, 0.1f, 0.05f)) : hull * kind.seat;
    }
    else
    {
        // From behind the turret or the hull, without the vehicle's roll. The driver's look starts a little downwards.
        const Vec3 ahead = turned * (aims ? Direction(turret->yaw.at, turret->pitch.at) : Direction(g_mine.yaw, 0));
        Vec3 look = ahead;
        if (!aims)
        {
            const float pitch = Within(asinf(Within(ahead.z, -1, 1)) + g_mine.pitch - DEG2RAD(7.0f), DEG2RAD(-60.0f), DEG2RAD(45.0f));
            look = Direction(atan2f(-ahead.x, ahead.y), pitch);
        }
        look.NormalizeSafe(Vec3(0, 1, 0));
        IVehicleHelper* pivot = vehicle->GetHelper("turretPos");
        const Vec3 middle = (aims && pivot ? pivot->GetWorldTM().GetTranslation() : hull * Vec3(0, 0, 2.0f)) + Vec3(0, 0, kind.up - 0.5f);
        const float back = aims ? kind.back : kind.back + 1.5f;
        IPhysicalEntity* skip[12] = {};
        const int skips = max(0, vehicle->GetSkipEntities(skip, 12));
        ray_hit ray;
        float room = back;
        if (gEnv->pPhysicalWorld->RayWorldIntersection(middle, -look * (back + 0.4f), ent_terrain | ent_static, rwi_stop_at_pierceable | rwi_colltype_any, &ray, 1, skip, skips))
            room = max(0.5f, ray.dist - 0.4f);
        view.position = middle - look * room;
        view.rotation = Quat::CreateRotationVDir(look);
        g_mine.ahead = room;
    }
    g_mine.eye = view.position;
    g_mine.look = view.rotation * Vec3(0, 1, 0);
    g_mine.seen = true;
    player.SetViewInVehicle(view.rotation);
}

EntityId SplitTurret::CurrentWeapon(IVehicle* vehicle, EntityId player, bool secondary)
{
    const Turret* turret = Of(player);
    if (!turret) return vehicle->GetCurrentWeaponId(player, secondary);
    if (turret->aims != player) return 0;
    for (const Gun& gun : turret->guns) if (gun.second == secondary) return gun.id;
    return 0;
}

bool SplitTurret::HasWeapon(IVehicle* vehicle, IVehicleSeat* seat, EntityId weapon)
{
    const EntityId player = seat->GetPassenger();
    const Turret* turret = Of(player);
    if (!turret) return vehicle->GetWeaponParentSeat(weapon) == seat;
    if (turret->aims == player) for (const Gun& gun : turret->guns) if (gun.id == weapon) return true;
    return false;
}

bool SplitTurret::ShowsWeapons(IVehicleSeat* seat, EntityId player)
{
    const ERole role = RoleOf(player);
    return role == Role_None ? seat->IsDriver() : role == Role_Aims;
}

void SplitTurret::Movement(EntityId player, SMovementState& state)
{
    EntityId id = 0;
    const Turret* turret = Of(player, &id);
    if (!turret) return;
    const bool mine = IsMine(player) && g_mine.seen;
    if (turret->aims != player)
    {
        if (mine) state.eyeDirection = g_mine.look;
        return;
    }
    IVehicle* vehicle = VehicleOf(id);
    if (!vehicle) return;
    const Vec3 barrel = Locator::Barrel(vehicle, *turret);
    IVehicleHelper* eye = vehicle->GetHelper(turret->kind->eye);
    const Vec3 from = mine ? g_mine.eye + g_mine.look * g_mine.ahead : eye ? eye->GetWorldTM().GetTranslation() : state.eyePosition;
    const Vec3 look = mine ? g_mine.look : barrel;
    state.eyePosition = state.weaponPosition = from;
    state.eyeDirection = state.aimDirection = state.fireDirection = look;
    state.fireTarget = from + look * 500.0f;
}

Vec3 SplitTurret::AimToSend(EntityId player, const Vec3& look)
{
    const Turret* turret = Of(player);
    return turret && turret->aims == player ? Direction(turret->yaw.at, turret->pitch.at) : look;
}

Vec3 SplitTurret::AimReceived(EntityId player, const Vec3& look)
{
    EntityId id = 0;
    Turret* turret = Of(player, &id);
    if (!turret || turret->aims != player) return look;
    IVehicle* vehicle = VehicleOf(id);
    if (!vehicle) return look;
    // In the first moment the other side may not know yet that it has the turret, and sends where it looks in the world.
    if (SplitScreen::Seconds() - turret->since > 0.6f && look.GetLengthSquared() > 0.5f)
    {
        turret->yaw.want = atan2f(-look.x, look.y);
        turret->pitch.want = Within(asinf(Within(look.z, -1, 1)), DEG2RAD(turret->kind->low), DEG2RAD(turret->kind->high));
        turret->heard = true;
    }
    return vehicle->GetEntity()->GetWorldRotation() * look;
}

const char* SplitTurret::Hint(float& alpha)
{
    const float age = SplitScreen::Seconds() - g_mine.hintSince;
    alpha = g_mine.hint.empty() || age < 0 || age > 6 ? 0 : age > 5 ? 6 - age : min(1.0f, age * 4);
    return g_mine.hint.c_str();
}
