#include "StdAfx.h"
#include "CoopGame.h"
#include "CoopCombat.h"
#include "CoopRules.h"
#include "Player.h"
#include "Weapon.h"
#include "Projectile.h"
#include "WeaponSystem.h"
#include "IPlayerInput.h"
#include "GameActions.h"
#include <ICmdLine.h>
#include <IItemSystem.h>
#include <IGameTokens.h>
#include <IScriptSystem.h>
#include <map>
#include <set>

// -coop_tacprobe (Reckoning, scripts/tac-test.ps1): the second client picks up the level's
// TAC gun (as its use request does) and the first gets the team's copy (as Coop:TeamItem
// does). The server starts the Warrior, names its two cannons as the TAC targets and moves
// each player where a cannon is in view; each client locks its own copy of that cannon and
// fires once it can. The server logs who locked and who fired.
namespace
{
constexpr TSynchedKey TacPhaseKey = 32080;
constexpr TSynchedKey TacPickerKey = 32081;
constexpr TSynchedKey TacAimKey = 32082;
const char* const TacClass = "TACGun_Fleet";
const char* const WarriorName = "Warrior_Bossfight";

void TacCheck(bool passed, const char* name)
{
    CryLogAlways("[CrysisCoop] TACPROBE check name=%s passed=%d", name, passed ? 1 : 0);
}

CWeapon* TacGun(CActor* actor)
{
    IInventory* inventory = actor ? actor->GetInventory() : nullptr;
    IEntityClass* type = gEnv->pEntitySystem->GetClassRegistry()->FindClass(TacClass);
    IItem* item = inventory && type ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(inventory->GetItemByClass(type)) : nullptr;
    return item ? static_cast<CWeapon*>(item->GetIWeapon()) : nullptr;
}

// A peer's own copy of the Warrior's cannon k (1 or 2).
EntityId Cannon(int k)
{
    IEntity* warrior = gEnv->pEntitySystem->FindEntityByName(WarriorName);
    SmartScriptTable cannons, cannon;
    ScriptHandle id;
    if (warrior && warrior->GetScriptTable() && warrior->GetScriptTable()->GetValue("SingularityCannons", cannons) &&
        cannons->GetAt(k, cannon) && cannon->GetValue("id", id)) return EntityId(id.n);
    return 0;
}

EntityId Token(int i)
{
    EntityId id = 0;
    const string name = string().Format("weapon.tacgun.target%d", i);
    if (IGameTokenSystem* tokens = g_pGame->GetIGameFramework()->GetIGameTokenSystem())
        if (tokens->FindToken(name.c_str())) tokens->GetTokenValueAs(name.c_str(), id);
    return id;
}

Vec3 Center(IEntity* entity)
{
    AABB box;
    entity->GetWorldBounds(box);
    return box.GetCenter();
}

void Aim(CPlayer* local, const Vec3& target)
{
    SMovementState movement;
    local->GetMovementController()->GetMovementState(movement);
    local->SetViewRotation(Quat::CreateRotationVDir((target - movement.eyePosition).GetNormalizedSafe()));
}

// Whether a ray from the eye reaches the cannon first.
bool Sees(const Vec3& eye, EntityId cannon, IPhysicalEntity* skip)
{
    IEntity* target = gEnv->pEntitySystem->GetEntity(cannon);
    if (!target) return false;
    ray_hit hit;
    if (!gEnv->pPhysicalWorld->RayWorldIntersection(eye, (Center(target) - eye) * 1.2f, ent_all,
        rwi_stop_at_pierceable | rwi_ignore_back_faces, &hit, 1, &skip, skip ? 1 : 0) || !hit.pCollider) return false;
    IEntity* seen = static_cast<IEntity*>(hit.pCollider->GetForeignData(PHYS_FOREIGN_ID_ENTITY));
    return seen && (seen->GetId() == cannon || seen->UnmapAttachedChild(hit.partid)->GetId() == cannon);
}

// The nearest floor near the player with headroom and a clear line to one of the cannons.
bool FindView(CPlayer* player, Vec3& spot, int& cannon)
{
    const Vec3 at = player->GetEntity()->GetWorldPos();
    IPhysicalEntity* skip = player->GetEntity()->GetPhysics();
    for (int ring = 0; ring <= 12; ++ring)
        for (int i = 0; i < (ring ? 16 : 1); ++i)
        {
            const float angle = i * gf_PI / 8;
            const Vec3 top = at + Vec3(cosf(angle) * ring * 3.0f, sinf(angle) * ring * 3.0f, 3.0f);
            ray_hit hit;
            if (!gEnv->pPhysicalWorld->RayWorldIntersection(top, Vec3(0, 0, -7), ent_static | ent_terrain,
                rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)) continue;
            const Vec3 floor = hit.pt;
            if (gEnv->pPhysicalWorld->RayWorldIntersection(floor + Vec3(0, 0, 0.2f), Vec3(0, 0, 1.8f), ent_static | ent_rigid |
                ent_sleeping_rigid | ent_terrain, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)) continue;
            for (int k = 1; k <= 2; ++k)
                if (Sees(floor + Vec3(0, 0, 1.7f), Cannon(k), skip)) { spot = floor + Vec3(0, 0, 0.05f); cannon = k; return true; }
        }
    return false;
}

void TacClient(CCoopGame& game, float now)
{
    CPlayer* local = static_cast<CPlayer*>(game.GetIGameFramework()->GetClientActor());
    auto* storage = game.GetSynchedStorage();
    IPlayerInput* input = local ? local->GetPlayerInput() : nullptr;
    if (!local || !storage || !input) return;
    int phase = 0, picker = 0;
    storage->GetGlobalValue(TacPhaseKey, phase);
    storage->GetEntityValue(local->GetEntityId(), TacPickerKey, picker);
    const CGameActions& actions = g_pGame->Actions();
    static float used = 0, logged = 0;
    static bool firePressed = false, everLocked = false, reported = false;
    static int presses = 0;
    CWeapon* gun = TacGun(local);
    if (phase != 2 || !gun)
    {
        if (phase >= 3 && !reported)
        {
            reported = true;
            CryLogAlways("[CrysisCoop] TACPROBE client result player=%s picker=%d everLocked=%d presses=%d",
                local->GetEntity()->GetName(), picker, everLocked ? 1 : 0, presses);
        }
        return;
    }
    IItem* current = local->GetCurrentItem();
    if (!current || current->GetEntityId() != gun->GetEntityId())
    {
        if (now - used >= 1) { used = now; local->SelectItemByName(TacClass, false); }
        return;
    }
    int k = 0;
    storage->GetEntityValue(local->GetEntityId(), TacAimKey, k);
    if (k != 1 && k != 2) k = picker ? 1 : 2;
    IEntity* target = gEnv->pEntitySystem->GetEntity(Cannon(k));
    if (!target) return;
    Aim(local, Center(target));
    const bool canFire = gun->CanFire();
    everLocked = everLocked || canFire;
    const bool wantFire = canFire && !firePressed;
    if (wantFire)
    {
        input->OnAction(actions.attack1, eAAM_OnPress, 1.0f);
        firePressed = true;
        ++presses;
        CryLogAlways("[CrysisCoop] TACPROBE client fire player=%s target=%u", local->GetEntity()->GetName(), target->GetId());
    }
    else if (firePressed)
    {
        input->OnAction(actions.attack1, eAAM_OnRelease, 0.0f);
        firePressed = false;
    }
    if (now - logged >= 0.5f)
    {
        logged = now;
        SMovementState movement;
        local->GetMovementController()->GetMovementState(movement);
        ray_hit hit;
        IPhysicalEntity* skip = local->GetEntity()->GetPhysics();
        IEntity* seen = nullptr;
        if (gEnv->pPhysicalWorld->RayWorldIntersection(movement.eyePosition, movement.eyeDirection * 1000.0f, ent_all,
            rwi_stop_at_pierceable | rwi_ignore_back_faces, &hit, 1, &skip, skip ? 1 : 0) && hit.pCollider)
            seen = static_cast<IEntity*>(hit.pCollider->GetForeignData(PHYS_FOREIGN_ID_ENTITY));
        CryLogAlways("[CrysisCoop] TACPROBE client state player=%s picker=%d k=%d target=%u tokens=%u,%u canFire=%d busy=%d lowered=%d "
            "seen=%s seenPart=%u dist=%.1f",
            local->GetEntity()->GetName(), picker, k, target->GetId(), Token(0), Token(1), canFire ? 1 : 0, gun->IsBusy() ? 1 : 0,
            gun->IsWeaponLowered() ? 1 : 0, seen ? seen->GetName() : "none",
            seen ? seen->UnmapAttachedChild(hit.partid)->GetId() : 0, hit.dist);
    }
}
}

void CoopCombat::UpdateTacProbe(CCoopRules& rules)
{
    static const bool enabled = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_tacprobe") != nullptr;
    if (!enabled) return;
    auto* game = static_cast<CCoopGame*>(g_pGame);
    const float now = gEnv->pTimer->GetCurrTime();
    if (!gEnv->bServer) { TacClient(*game, now); return; }

    std::vector<CPlayer*> players;
    IActorIteratorPtr it = game->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = it->Next())
        if (actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode())
            players.push_back(static_cast<CPlayer*>(actor));
    static float seenAt = -1, stepAt = -1, logged = 0;
    static int step = 0;
    static std::set<EntityId> shots;
    static std::map<EntityId, int> fired, locked;
    if (players.size() < 2 || step >= 6) return;
    std::sort(players.begin(), players.end(), [](CPlayer* a, CPlayer* b) { return a->GetChannelId() < b->GetChannelId(); });
    if (seenAt < 0) seenAt = now;
    if (now - seenAt < 6) return;
    CPlayer* host = players[0];
    CPlayer* picker = players[1];
    auto* storage = game->GetServerSynchedStorage();
    IEntity* item = gEnv->pEntitySystem->FindEntityByName("hidden_TAC_Gun");
    if (!storage) return;

    if (step == 0)
    {
        if (!item) { TacCheck(false, "PlacedGunFound"); step = 6; return; }
        for (CPlayer* p : players)
            if (CNanoSuit* suit = p->GetNanoSuit()) suit->SetInvulnerability(true);
        storage->SetEntityValue(picker->GetEntityId(), TacPickerKey, 1);
        picker->PickUpItem(item->GetId(), true);
        CryLogAlways("[CrysisCoop] TACPROBE server step=1 host=%s(ch=%u) picker=%s(ch=%u)", host->GetEntity()->GetName(),
            host->GetChannelId(), picker->GetEntity()->GetName(), picker->GetChannelId());
        stepAt = now;
        step = 1;
    }
    else if (step == 1 && now - stepAt >= 2)
    {
        CWeapon* gun = TacGun(picker);
        TacCheck(gun && gun->GetEntityId() == item->GetId(), "PlacedGunPicked");
        rules.ShareItem(TacClass);
        stepAt = now;
        step = 2;
    }
    else if (step == 2)
    {
        const bool shared = TacGun(host) != nullptr;
        if (!shared && now - stepAt < 5) return;
        TacCheck(shared, "TeamItemShared");
        static const char WarriorStart[] =
            "local w = System.GetEntityByName('Warrior_Bossfight'); "
            "local ok, err = pcall(function() w:Event_Reset(); w:Event_UnHide(); w:Event_Enable(); end); "
            "System.LogAlways('[CrysisCoop] TACPROBE server lua warrior='..tostring(w and w.id)..' ok='..tostring(ok)..' err='..tostring(err)"
            "..' cannons='..tostring(w and w.SingularityCannons and #w.SingularityCannons));";
        gEnv->pScriptSystem->ExecuteBuffer(WarriorStart, sizeof(WarriorStart) - 1, "TacProbe");
        rules.MovePlayer(picker, Vec3(1518, 1745, 123), Ang3(ZERO));
        rules.MovePlayer(host, Vec3(1510, 1745, 123), Ang3(ZERO));
        CryLogAlways("[CrysisCoop] TACPROBE server warrior enabled cannons=%u,%u", Cannon(1), Cannon(2));
        stepAt = now;
        step = 3;
    }
    else if (step == 3 && now - stepAt >= 12)
    {
        if (IGameTokenSystem* tokens = game->GetIGameFramework()->GetIGameTokenSystem())
            for (int i = 0; i < 2; ++i)
                tokens->SetOrCreateToken(string().Format("weapon.tacgun.target%d", i).c_str(), TFlowInputData(Cannon(i + 1)));
        storage->SetGlobalValue(TacPhaseKey, 2);
        CryLogAlways("[CrysisCoop] TACPROBE server targets=%u,%u", Cannon(1), Cannon(2));
        stepAt = now;
        step = 4;
    }
    else if (step == 4)
    {
        // The nukes the server launched, by their shooter; and whose gun the server holds locked.
        IEntityClass* ammo = gEnv->pEntitySystem->GetClassRegistry()->FindClass("tacgunprojectileEx");
        IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
        while (IEntity* entity = entities->Next())
            if (entity->GetClass() == ammo && shots.insert(entity->GetId()).second)
                if (CProjectile* projectile = g_pGame->GetWeaponSystem()->GetProjectile(entity->GetId()))
                {
                    ++fired[projectile->GetOwnerId()];
                    CryLogAlways("[CrysisCoop] TACPROBE server shot owner=%u", projectile->GetOwnerId());
                }
        for (CPlayer* p : { host, picker })
            if (CWeapon* gun = TacGun(p))
                if (gun->CanFire()) ++locked[p->GetEntityId()];
        // The Warrior hovers about; whoever has not locked yet moves where a cannon is in view.
        static float viewedAt = -10;
        if (now - viewedAt >= 3)
        {
            viewedAt = now;
            for (CPlayer* p : { host, picker })
            {
                int k = 0;
                storage->GetEntityValue(p->GetEntityId(), TacAimKey, k);
                SMovementState movement;
                p->GetMovementController()->GetMovementState(movement);
                if (fired[p->GetEntityId()] || ((k == 1 || k == 2) && Sees(movement.eyePosition, Cannon(k), p->GetEntity()->GetPhysics())))
                    continue;
                Vec3 spot;
                int cannon = 0;
                if (FindView(p, spot, cannon))
                {
                    if (spot.GetDistance(p->GetEntity()->GetWorldPos()) > 0.5f) rules.MovePlayer(p, spot, Ang3(ZERO));
                    storage->SetEntityValue(p->GetEntityId(), TacAimKey, cannon);
                    CryLogAlways("[CrysisCoop] TACPROBE server view ch=%u cannon=%d at=%.1f,%.1f,%.1f", p->GetChannelId(), cannon,
                        spot.x, spot.y, spot.z);
                }
                else CryLogAlways("[CrysisCoop] TACPROBE server view ch=%u none", p->GetChannelId());
            }
        }
        if (now - logged >= 1)
        {
            logged = now;
            for (CPlayer* p : { host, picker })
            {
                CWeapon* gun = TacGun(p);
                CryLogAlways("[CrysisCoop] TACPROBE server state ch=%u current=%s serverLocked=%d fired=%d", p->GetChannelId(),
                    p->GetCurrentItem() ? p->GetCurrentItem()->GetEntity()->GetClass()->GetName() : "none",
                    gun && gun->CanFire() ? 1 : 0, fired[p->GetEntityId()]);
            }
        }
        if ((fired[host->GetEntityId()] && fired[picker->GetEntityId()]) || now - stepAt >= 75)
        {
            TacCheck(locked[host->GetEntityId()] > 0, "ServerLockHost");
            TacCheck(locked[picker->GetEntityId()] > 0, "ServerLockPicker");
            TacCheck(fired[host->GetEntityId()] > 0, "FiredHost");
            TacCheck(fired[picker->GetEntityId()] > 0, "FiredPicker");
            storage->SetGlobalValue(TacPhaseKey, 3);
            stepAt = now;
            step = 5;
        }
    }
    else if (step == 5 && now - stepAt >= 3)
    {
        CryLogAlways("[CrysisCoop] TACPROBE server done");
        step = 6;
    }
}
