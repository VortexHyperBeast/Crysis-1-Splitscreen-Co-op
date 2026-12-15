#pragma once
#include "GameRules.h"
#include <ILevelSystem.h>

// The campaign's AI relationship is authoritative. Clients receive it through
// synched storage because they deliberately have no AI objects of their own.
class CProjectile;
class CActor;
class CCoopRules;

namespace CoopCombat
{
bool Active();
bool IsFriendlyNpc(IEntity* entity, IActor* player = nullptr);
bool ShouldLowerWeapon(IEntity* entity, IActor* player);
bool HasFriendlyCrew(struct IVehicle* vehicle, IActor* player);
// CSingle::IsValidAutoAimTarget's hostility test (homing missile lock-on),
// which reads the AI that a client does not have.
bool IsAutoAimTarget(IEntity* entity, IActor* player);
void UpdateLockProbe();
float FriendlyFireRatio();
// The host's "Show kills" option: multiplayer's kill log and its kill lines in
// the battle log (-coop_showkills on the server). The campaign shows neither.
bool ShowKills();
// A kill message's name for an actor: a player's own name, otherwise its kind
// (Korean soldier, officer, Trooper...) in the game's language. Empty for non-actors.
wstring KillName(EntityId id);
float DamageScale(EntityId shooter, EntityId target);
void ExplosionSkips(const ExplosionInfo& explosion, std::vector<IPhysicalEntity*>& skips);
void FilterExplosion(const ExplosionInfo& explosion, CGameRules::TExplosionAffectedEntities& affected);
// A remote shooter's shots reach a client as one message each; over a real
// link (VPN latency) three or four arrive in the same frame and, replayed at
// once, leave the muzzle as a bunch of parallel tracers.
// The client spaces them at the weapon's own fire rate instead.
bool QueueRemoteShot(class CWeapon* weapon, const Vec3& hit, int predictionHandle);
void UpdateRemoteShots();
// A stop that arrives while shots are still queued waits for the last of them, so a
// rapid weapon's fire loop ends with its last shot, as on the shooter's own client.
// A start arriving before then cancels the stop and the burst goes on.
bool DeferRemoteStop(class CWeapon* weapon);
bool CancelRemoteStop(class CWeapon* weapon);
// An NPC's reload, melee, throw or select signal reached the client: the server
// fired every shot still queued before it, so they are dropped, not replayed.
void DropRemoteShots(EntityId ownerId);
// Actors whose server collision does not follow the model players see: the headless
// server has no clips, and a Hunter's skeleton stays in one pose metres from it.
bool HasUnanimatedCollider(IEntity* entity);
// A client's copy of its own player's rocket struck such an actor: the server explodes
// the rocket there (CCoopRules::SvRocketImpact).
void RocketCollision(::CProjectile& rocket, const SGameObjectEvent& event);
// The campaign's freezing of a player, which the actor scripts keep for single player.
void InstallFrostScript();
// During the client's offhand item pickup reach (eOHS_PICKING_ITEM) and the
// round-trip until ClPickUp arrives, keep the item's physics disabled so moving
// it into the player's hand cannot shove the player backwards.
void BeginItemPickup(IEntity* entity);
void FinishItemPickup(IEntity* entity);
void CancelItemPickup(EntityId id);
void ClearItemPickup(EntityId id);
bool IsPickingUpItem(EntityId id);
void KeepItemPickupDisabled(IEntity* entity, bool updateOrigin);
void UpdateItemPickups();
// A dropped/exchanged weapon ignores player collisions while it is in flight, and
// afterwards until no player overlaps it (a living entity inside an item is shoved
// out of it). Both sides: the server moves the players, and CItem::Drop's
// IgnoreCollision(true) covers only the owner and only there.
void SetDroppedItemPlayerCollision(IEntity* entity, bool collide);
// COffHand's weapon exchange on a client. The server drops the old weapon a round
// trip later, so the client leaves it now as CItem::Drop does in single player;
// the offhand would otherwise holster the old weapon and reselect it once dropped,
// and CItem::Select hides an ownerless item.
bool DropExchangeItem(CActor* player, IItem* item);
// Single-player AI perception events restored on the co-op server (weapon fire,
// bullet near-misses/impacts, explosions and hits) with sleeping-AI wakeup.
void OnServerWeaponSound(IEntity* itemEntity, IEntity* ownerEntity, float aiRadius);
bool AllowRapidSound(EntityId weaponId);
void OnServerShot(EntityId shooterId, const Vec3& pos, const Vec3& dir, float range);
void OnServerBulletHit(EntityId shooterId, const Vec3& pos, float soundRadius);
void OnServerExplosion(EntityId shooterId, const Vec3& pos, float radius);
void OnServerHit(EntityId shooterId, EntityId targetId, const Vec3& pos);
// CNanoSuit::Hit runs player_damage_armormode only for a local client actor, so
// on a headless server clients never see it; replay it on ClDamageIndicator.
void OnClientDamageIndicator(EntityId shooterId, EntityId weaponId);
// -coop_aisuitprobe (Relic, scripts/nanosuit-ai-test.ps1): exercises AI nanosuit
// mode replication, cloak rendering, headshot protection, armor absorption and regen.
void UpdateAiSuitProbe(CCoopRules& rules);
void UpdateReactorProbe(CCoopRules& rules);
void UpdateExodusLtvProbe(CCoopRules& rules);
void UpdateTodProbe(CCoopRules& rules);
void UpdateTransitionProbe(CCoopRules& rules);
void UpdateSprayProbe(CCoopRules& rules);
void UpdateTankGunProbe(CCoopRules& rules);
// -coop_tacprobe (Reckoning, scripts/tac-test.ps1): TAC gun pickup, team share, lock and fire per client.
void UpdateTacProbe(CCoopRules& rules);
}

// Multiplayer loads the items' "mp" variants (Weapons/Multiplayer, Ammo/Multiplayer):
// deathmatch damage, spread and recoil. The campaign uses the single-player ones.
class CCoopItemConfiguration final : public ILevelSystemListener
{
public:
    void Init(IGameFramework* framework);
    void Shutdown(IGameFramework* framework);
    void OnLoadingStart(ILevelInfo* level) override;
    void OnLoadingComplete(ILevel*) override;
    void OnLoadingError(ILevelInfo*, const char*) override {}
    void OnLevelNotFound(const char*) override {}
    void OnLoadingProgress(ILevelInfo*, int) override {}
};

class CCoopCombat
{
public:
    void UpdateServer(float frameTime, CGameRules& rules);
private:
    float m_relationshipTimer = 0;
    uint32 m_abandonVehicles = 0;
    bool m_scriptInstalled = false;
};
