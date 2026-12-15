#include "StdAfx.h"
#include "AIProbe.h"
#include "CoopGame.h"
#include "CoopCombat.h"
#include "CoopRules.h"
#include "Player.h"
#include "Weapon.h"
#include "IPlayerInput.h"
#include "GameActions.h"
#include <IActionMapManager.h>
#include <ICmdLine.h>
#include <IItemSystem.h>
#include <IAgent.h>
#include <IWorldQuery.h>
#include <IGameTokens.h>
#include <IMovieSystem.h>

namespace
{
constexpr TSynchedKey PhaseKey = 32020;
constexpr TSynchedKey StartedKey = 32021;
constexpr float PhaseSeconds = 8;

void Check(bool passed, const char* name, int role)
{
    CryLogAlways("[CrysisCoop] FRIENDLY check role=%d name=%s passed=%d", role, name, passed ? 1 : 0);
}

CActor* Npc(CCoopGame& game, const char* name)
{
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name);
    return entity ? static_cast<CActor*>(game.GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId())) : nullptr;
}

void Hit(CCoopGame& game, CActor* source, CActor* target, const char* type, float damage)
{
    HitInfo hit;
    hit.shooterId = source->GetEntityId();
    hit.targetId = target->GetEntityId();
    hit.damage = damage;
    hit.type = game.GetGameRules()->GetHitTypeId(type);
    hit.pos = target->GetEntity()->GetWorldPos() + Vec3(0, 0, 1);
    hit.dir = Vec3(0, 1, 0);
    game.GetGameRules()->ServerHit(hit);
}

void Explode(CCoopGame& game, CActor* source, CActor* target, float damage)
{
    ExplosionInfo explosion;
    explosion.shooterId = source ? source->GetEntityId() : 0;
    explosion.pos = target->GetEntity()->GetWorldPos() + Vec3(0, 0, 1);
    explosion.damage = damage;
    explosion.radius = explosion.physRadius = 3;
    explosion.minRadius = explosion.minPhysRadius = 2;
    explosion.pressure = 2000;
    explosion.type = game.GetGameRules()->GetHitTypeId("frag");
    game.GetGameRules()->ServerExplosion(explosion);
}
}

void CAIProbe::UpdateFriendly(CCoopGame& game, float now)
{
    auto* framework = game.GetIGameFramework();
    auto* rules = game.GetGameRules();
    CActor* friendly = Npc(game, "CoopEnemy1");
    CActor* enemy = Npc(game, "CoopEnemy2");
    CActor* first = rules->GetActorByChannelId(1);
    CActor* second = rules->GetActorByChannelId(2);
    if (m_role == 0)
    {
        if (m_fixturePlaced && now - m_placedAt >= 46) { gEnv->pSystem->Quit(); return; }
        if (!friendly || !enemy || !first || !second || first->GetHealth() <= 0 || second->GetHealth() <= 0 ||
            first->GetSpectatorMode() || second->GetSpectatorMode()) return;
        auto* storage = game.GetServerSynchedStorage();
        if (!m_fixturePlaced)
        {
            // A controlled fixture uses the real Grunt with its normal health
            // and damage scripts. Only its AI species becomes the player's.
            SmartScriptTable properties;
            friendly->GetEntity()->GetScriptTable()->GetValue("Properties", properties);
            properties->SetValue("species", 0);
            IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = actors->Next())
            {
                if (IAIObject* ai = actor->GetEntity()->GetAI())
                {
                    if (actor == friendly)
                        if (IAIActor* aiActor = ai->CastToIAIActor())
                        {
                            AgentParameters parameters = aiActor->GetParameters();
                            parameters.m_nSpecies = 0;
                            aiActor->SetParameters(parameters);
                        }
                    ai->Event(AIEVENT_DISABLE, nullptr);
                }
            }
            m_friendlyHealth = friendly->GetHealth();
            m_enemyHealth = enemy->GetHealth();
            m_fixturePlaced = true;
            m_placedAt = now;
            storage->SetGlobalValue(StartedKey, true);
            CryLogAlways("[CrysisCoop] FRIENDLY fixture ready health=%d fallen=%d", m_friendlyHealth, friendly->IsFallen());
        }
        const int phase = min(5, int((now - m_placedAt) / PhaseSeconds));
        if (phase != m_friendlyPhase)
        {
            m_friendlyPhase = phase;
            m_friendlyChecked = false;
            storage->SetGlobalValue(PhaseKey, phase);
            gEnv->pConsole->GetCVar("g_friendlyfireratio")->Set(phase == 1 || phase == 4 ? 1.0f : 0.0f);
            CryLogAlways("[CrysisCoop] FRIENDLY phase=%d", phase);
            if (phase <= 1)
            {
                for (CActor* player : {first, second})
                {
                    const int health = friendly->GetHealth();
                    for (const char* type : {"bullet", "melee", "frag"}) Hit(game, player, friendly, type, 10000);
                    Check(friendly->GetHealth() == health && health > 0, phase ? "NpcHitsOn" : "NpcHitsOff", 0);
                    SimpleHitInfo simple;
                    simple.shooterId = player->GetEntityId();
                    simple.targetId = friendly->GetEntityId();
                    simple.type = 1;
                    simple.value = 10;
                    rules->ServerSimpleHit(simple);
                    simple.type = 0xe;
                    simple.value = 1;
                    rules->ServerSimpleHit(simple);
                    Check(!rules->IsFrozen(friendly->GetEntityId()) && !friendly->IsFallen(), "NpcSimpleHits", 0);
                }
                IGameRules::SGameCollision collision = {};
                collision.pSrcEntity = friendly->GetEntity();
                collision.pTrgEntity = first->GetEntity();
                Check(!rules->OnCollision(collision), "NpcCollision", 0);
                Explode(game, first, friendly, 10000);
                if (phase == 1) Explode(game, nullptr, friendly, 10000);
            }
            if (phase == 3 || phase == 4)
            {
                if (phase == 3)
                {
                    // Both existing placements see the NPC, but a rock may
                    // obstruct the line between the players. Validate that
                    // separate line before checking their aiming feedback.
                    const Vec3 origin = first->GetEntity()->GetWorldPos();
                    bool placed = false;
                    for (int y = -8; y <= 8 && !placed; y += 2)
                        for (int x = -8; x <= 8 && !placed; x += 2)
                        {
                            if (x*x + y*y < 25 || x*x + y*y > 81) continue;
                            Vec3 position;
                            if (!friendly->GetEntity()->GetAI()->GetValidPositionNearby(origin + Vec3(float(x), float(y), 0), position)) continue;
                            ray_hit obstruction;
                            if (gEnv->pPhysicalWorld->RayWorldIntersection(origin + Vec3(0, 0, 1.6f), position - origin + Vec3(0, 0, -0.4f),
                                ent_terrain | ent_static | ent_rigid, rwi_stop_at_pierceable, &obstruction, 1)) continue;
                            rules->MovePlayer(second, position + Vec3(0, 0, 0.15f), Ang3(ZERO));
                            placed = true;
                        }
                    Check(placed, "PlayerSightLine", 0);
                }
                auto* player = static_cast<CPlayer*>(second);
                player->GetNanoSuit()->SetMode(NANOMODE_SPEED);
                player->GetNanoSuit()->SetSuitEnergy(0);
                second->SetHealth(100);
                Hit(game, first, second, "bullet", 20);
                Check(phase == 3 ? second->GetHealth() == 100 : second->GetHealth() < 100, phase == 3 ? "PlayerHitOff" : "PlayerHitOn", 0);
                if (phase == 4)
                {
                    gEnv->pConsole->GetCVar("g_friendlyfireratio")->Set(0.5f);
                    second->SetHealth(100);
                    Hit(game, first, second, "bullet", 20);
                    Check(second->GetHealth() == 90, "PlayerHitHalf", 0);
                    Hit(game, second, second, "bullet", 20);
                    Check(second->GetHealth() == 70, "SelfDamage", 0);
                    gEnv->pConsole->GetCVar("g_friendlyfireratio")->Set(1.0f);
                }
                second->SetHealth(100);
                Explode(game, first, second, 20);
            }
        }
        const float inPhase = now - m_placedAt - phase * PhaseSeconds;
        if (!m_friendlyChecked && inPhase >= (phase == 2 ? 6.0f : 2.0f))
        {
            m_friendlyChecked = true;
            if (phase <= 1)
            {
                CryLogAlways("[CrysisCoop] FRIENDLY explosion health=%d baseline=%d fallen=%d scale=%.2f", friendly->GetHealth(), m_friendlyHealth,
                    friendly->IsFallen(), CoopCombat::DamageScale(first->GetEntityId(), friendly->GetEntityId()));
                Check(friendly->GetHealth() == m_friendlyHealth && !friendly->IsFallen(), phase ? "NpcExplosionOn" : "NpcExplosionOff", 0);
            }
            if (phase == 2) Check(enemy->GetHealth() < m_enemyHealth, "EnemyDamaged", 0);
            if (phase == 3 || phase == 4)
                Check(phase == 3 ? second->GetHealth() == 100 : second->GetHealth() < 100, phase == 3 ? "PlayerExplosionOff" : "PlayerExplosionOn", 0);
        }
        return;
    }

    IActor* local = framework->GetClientActor();
    if (!local) return;
    auto* player = static_cast<CPlayer*>(local);
    if (player->GetSpectatorMode()) { rules->ChangeSpectatorMode(player, 0, 0, true); return; }
    if (!m_spawned)
    {
        m_spawned = true;
        CryLogAlways("[CrysisCoop] AI spawned role=%d channel=%u", m_role, local->GetChannelId());
    }
    framework->GetIActionMapManager()->Enable(false);
    int phase = -1;
    bool started = false;
    auto* storage = game.GetSynchedStorage();
    if (!storage || !storage->GetGlobalValue(StartedKey, started) || !started || !storage->GetGlobalValue(PhaseKey, phase)) return;
    CActor* target = phase <= 1 ? friendly : phase == 2 ? enemy : (m_role == 1 ? second : first);
    IPlayerInput* input = player->GetPlayerInput();
    CWeapon* weapon = local->GetCurrentItem() ? static_cast<CWeapon*>(local->GetCurrentItem()->GetIWeapon()) : nullptr;
    if (!target || !input || !weapon || phase >= 5)
    {
        if (phase >= 5) gEnv->pSystem->Quit();
        return;
    }
    if (phase != m_friendlyPhase)
    {
        input->OnAction(game.Actions().attack1, eAAM_OnRelease, 0);
        m_friendlyPhase = phase;
        m_phaseStarted = now;
        m_friendlyChecked = false;
        m_friendlyAmmo = -1;
        m_friendlyCapture = now + 6.5f;
    }
    Vec3 chest = target->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.0f);
    if (ICharacterInstance* character = target->GetEntity()->GetCharacter(0))
    {
        const int spine = target->GetBoneID(BONE_SPINE2);
        if (spine >= 0) chest = target->GetEntity()->GetSlotWorldTM(0).TransformPoint(character->GetISkeletonPose()->GetAbsJointByID(spine).t);
    }
    SMovementState movement;
    player->GetMovementController()->GetMovementState(movement);
    player->SetViewRotation(Quat::CreateRotationVDir((chest - movement.eyePosition).GetNormalizedSafe()));
    const float inPhase = now - m_phaseStarted;
    IFireMode* fire = weapon->GetFireMode(weapon->GetCurrentFireMode());
    const int ammo = fire ? fire->GetAmmoCount() + weapon->GetInventoryAmmoCount(fire->GetAmmoType()) : 0;
    if (inPhase >= 3 && m_friendlyAmmo < 0 && fire) m_friendlyAmmo = ammo;
    const bool shoot = phase <= 2 && inPhase >= 3 && inPhase <= 7;
    input->OnAction(game.Actions().attack1, shoot ? eAAM_OnPress : eAAM_OnRelease, shoot ? 1.0f : 0.0f);
    if (!m_friendlyChecked && inPhase >= 6 && fire)
    {
        m_friendlyChecked = true;
        const EntityId look = local->GetGameObject()->GetWorldQuery()->GetLookAtEntityId();
        bool syncedFriendly = false;
        const bool hasFriendly = storage->GetEntityValue(friendly->GetEntityId(), 32019, syncedFriendly);
        CryLogAlways("[CrysisCoop] FRIENDLY aim role=%d phase=%d look=%u target=%u raised=%d lowered=%d pending=%d friendly=%d synced=%d ratio=%.2f eye=%.3f targetZ=%.3f",
            m_role, phase, look, target->GetEntityId(), weapon->IsWeaponRaised(), weapon->IsWeaponLowered(), weapon->IsPendingFireRequest(),
            syncedFriendly, hasFriendly, CoopCombat::FriendlyFireRatio(), (local->GetEntity()->GetWorldPos() + player->GetLocalEyePos()).z, target->GetEntity()->GetWorldPos().z);
        const bool lower = phase <= 1;
        Check(weapon->IsWeaponLowered() == lower, phase <= 1 ? (phase ? "NpcLoweredOn" : "NpcLoweredOff") :
            phase == 2 ? "EnemyUnlocked" : phase == 3 ? "PlayerUnlockedOff" : "PlayerUnlockedOn", m_role);
        if (phase <= 1) Check(ammo == m_friendlyAmmo, phase ? "NpcAmmoOn" : "NpcAmmoOff", m_role);
        if (phase == 2) Check(ammo < m_friendlyAmmo, "EnemyFired", m_role);
    }
    if (!m_capturePath.empty() && now >= m_friendlyCapture)
    {
        m_friendlyCapture = now + 1000;
        string path;
        path.Format("%s/friendly-phase%d.jpg", m_capturePath.c_str(), phase);
        gEnv->pRenderer->ScreenShot(path.c_str());
        CryLogAlways("[CrysisCoop] FRIENDLY capture role=%d phase=%d file=%s", m_role, phase, path.c_str());
    }
}

namespace CoopCombat
{
namespace
{
void SuitProbeCheck(bool passed, const char* name)
{
    CryLogAlways("[CrysisCoop] AISUIT check name=%s passed=%d", name, passed ? 1 : 0);
}

void RunSuitModeLua(const char* entityName, const char* modeExpr)
{
    string lua;
    lua.Format("local e = System.GetEntityByName('%s'); if e and e.NanoSuitMode then e:NanoSuitMode(%s); end", entityName, modeExpr);
    gEnv->pScriptSystem->ExecuteBuffer(lua.c_str(), lua.size(), "CoopAiSuitProbe");
}
}

void UpdateAiSuitProbe(CCoopRules& rules)
{
    static const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_aisuitprobe");
    if (!arg) return;
    auto* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
    IEntity* npcEntity = gEnv->pEntitySystem->FindEntityByName("NK_Suit_1");
    auto* npc = npcEntity ? static_cast<CPlayer*>(actors->GetActor(npcEntity->GetId())) : nullptr;
    const float now = gEnv->pTimer->GetCurrTime();

    if (!gEnv->bServer)
    {
        IActor* local = g_pGame->GetIGameFramework()->GetClientActor();
        if (!local || !npc) return;
        const float dist = local->GetEntity()->GetWorldPos().GetDistance(npcEntity->GetWorldPos());
        if (dist > 60.0f) return;
        static int lastKey = -1;
        static float nextLog = 0;
        CNanoSuit* suit = npc->GetNanoSuit();
        const int mode = (suit && suit->IsActive()) ? int(suit->GetMode()) : -1;
        const int cloak = (suit && suit->GetCloak()->IsActive()) ? 1 : 0;
        auto* rp = static_cast<IEntityRenderProxy*>(npcEntity->GetProxy(ENTITY_PROXY_RENDER));
        const int layer = (rp && (rp->GetMaterialLayersMask() & MTL_LAYER_CLOAK)) ? 1 : 0;
        int weaponCloak = -1;
        if (IItem* item = npc->GetCurrentItem())
            if (auto* irp = static_cast<IEntityRenderProxy*>(item->GetEntity()->GetProxy(ENTITY_PROXY_RENDER)))
                weaponCloak = (irp->GetMaterialLayersMask() & MTL_LAYER_CLOAK) ? 1 : 0;
        const int alive = npc->GetHealth() > 0 ? 1 : 0;
        const int hidden = npcEntity->IsHidden() ? 1 : 0;
        const int key = ((mode + 2) << 9) | (cloak << 5) | (layer << 4) | ((weaponCloak + 1) << 2) | (alive << 1) | hidden;
        if (key != lastKey || now >= nextLog)
        {
            lastKey = key;
            nextLog = now + 2.0f;
            CryLogAlways("[CrysisCoop] AISUIT client name=NK_Suit_1 mode=%d cloak=%d layer=%d weaponCloak=%d alive=%d hidden=%d hasSuit=%d dist=%.1f",
                mode, cloak, layer, weaponCloak, alive, hidden, suit ? 1 : 0, dist);
        }
        return;
    }

    static float seenAt = -1.0f;
    static float startedAt = -1.0f;
    static int step = 0;
    static int healthAfterHits = 0;
    static float energyAfterHits = 0.0f;
    std::vector<CPlayer*> players;
    IActorIteratorPtr it = actors->CreateActorIterator();
    while (IActor* actor = it->Next())
        if (actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode())
            players.push_back(static_cast<CPlayer*>(actor));
    if (players.size() < 2 || !npc) return;
    if (seenAt < 0.0f) seenAt = now;
    // Wait until Relic's opening scene (cine_1_rendezvous 35.5 s + black_bars 5 s) finishes.
    if (now - seenAt < 42.0f) return;
    if (startedAt < 0.0f)
    {
        startedAt = now;
        const Vec3 base = npcEntity->GetWorldPos();
        for (size_t i = 0; i < players.size(); ++i)
        {
            if (CNanoSuit* ps = players[i]->GetNanoSuit()) ps->SetInvulnerability(true);
            const Vec3 pos = base + Vec3(4.0f + float(i) * 2.0f, -4.0f, 0.5f);
            rules.MovePlayer(players[i], pos, Ang3(ZERO));
        }
        if (npcEntity->IsHidden()) npcEntity->Hide(false);
        if (IAIObject* ai = npcEntity->GetAI()) ai->Event(AIEVENT_DISABLE, nullptr);
        {
            const char* drawLua = "local e = System.GetEntityByName('NK_Suit_1'); if e and e.DrawWeaponNow then e:DrawWeaponNow(); end";
            gEnv->pScriptSystem->ExecuteBuffer(drawLua, strlen(drawLua), "CoopAiSuitDraw");
        }
        CNanoSuit* suit = npc->GetNanoSuit();
        SmartScriptTable props;
        int bNanoSuit = 0;
        if (IScriptTable* st = npcEntity->GetScriptTable())
            if (st->GetValue("Properties", props)) props->GetValue("bNanoSuit", bNanoSuit);
        CryLogAlways("[CrysisCoop] AISUIT server init bNanoSuit=%d hasSuit=%d active=%d mode=%d hp=%d/%d energy=%.1f",
            bNanoSuit, suit ? 1 : 0, (suit && suit->IsActive()) ? 1 : 0, suit ? int(suit->GetMode()) : -1,
            npc->GetHealth(), npc->GetMaxHealth(), suit ? suit->GetSuitEnergy() : -1.0f);
        SuitProbeCheck(bNanoSuit == 1, "PropBNanoSuit");
        SuitProbeCheck(suit && suit->IsActive(), "ServerHasSuit");
        SuitProbeCheck(npc->GetMaxHealth() == 500 && npc->GetHealth() == 500, "ServerMaxHealth500");
        SuitProbeCheck(suit && suit->GetMode() == NANOMODE_DEFENSE, "InitialArmorMode");
        step = 1;
        return;
    }

    const float elapsed = now - startedAt;
    if (step == 1 && elapsed >= 3.0f)
    {
        RunSuitModeLua("NK_Suit_1", "BasicAI.SuitMode.SUIT_CLOAK");
        CNanoSuit* suit = npc->GetNanoSuit();
        CryLogAlways("[CrysisCoop] AISUIT server cloak mode=%d active=%d", suit ? int(suit->GetMode()) : -1,
            (suit && suit->GetCloak()->IsActive()) ? 1 : 0);
        SuitProbeCheck(suit && suit->GetMode() == NANOMODE_CLOAK && suit->GetCloak()->IsActive(), "ServerCloakMode");
        step = 2;
    }
    else if (step == 2 && elapsed >= 6.0f)
    {
        RunSuitModeLua("NK_Suit_1", "BasicAI.SuitMode.SUIT_POWER");
        CNanoSuit* suit = npc->GetNanoSuit();
        CryLogAlways("[CrysisCoop] AISUIT server strength mode=%d cloak=%d", suit ? int(suit->GetMode()) : -1,
            (suit && suit->GetCloak()->IsActive()) ? 1 : 0);
        SuitProbeCheck(suit && suit->GetMode() == NANOMODE_STRENGTH && !suit->GetCloak()->IsActive(), "ServerStrengthMode");
        step = 3;
    }
    else if (step == 3 && elapsed >= 9.0f)
    {
        RunSuitModeLua("NK_Suit_1", "BasicAI.SuitMode.SUIT_ARMOR");
        CNanoSuit* suit = npc->GetNanoSuit();
        if (suit) suit->SetSuitEnergy(NANOSUIT_ENERGY);
        npc->SetHealth(500);
        auto fireHit = [&](const char* mat, float dmg) {
            HitInfo hit;
            hit.shooterId = players[0]->GetEntityId();
            hit.targetId = npcEntity->GetId();
            hit.damage = dmg;
            hit.type = rules.GetHitTypeId("bullet");
            hit.material = rules.GetHitMaterialId(mat);
            hit.pos = npcEntity->GetWorldPos() + Vec3(0, 0, 1.5f);
            hit.dir = Vec3(0, 1, 0);
            rules.ServerHit(hit);
        };
        // Hit 1: 50-dmg headshot -> SP converts to torso (60), absorbed by 100-HP armor energy.
        fireHit("mat_head", 50.0f);
        const int hp1 = npc->GetHealth();
        const float en1 = suit ? suit->GetSuitEnergy() : -1.0f;
        // Hit 2: 100-dmg headshot -> SP converts to torso (120), remaining 40 armor absorbs 40 -> 80 HP dmg.
        fireHit("mat_head", 100.0f);
        const int hp2 = npc->GetHealth();
        const float en2 = suit ? suit->GetSuitEnergy() : -1.0f;
        // Hit 3: 100-dmg torso at 0 energy -> SP 30% armor floor -> 120 * 0.7 = 84 dmg (not 120!).
        fireHit("mat_torso", 100.0f);
        const int hp3 = npc->GetHealth();
        const float en3 = suit ? suit->GetSuitEnergy() : -1.0f;
        CryLogAlways("[CrysisCoop] AISUIT server combat hp1=%d en1=%.1f hp2=%d en2=%.1f hp3=%d en3=%.1f",
            hp1, en1, hp2, en2, hp3, en3);
        SuitProbeCheck(hp1 == 500 && en1 < 190.0f && en1 > 0.0f, "HeadshotAbsorbedByArmor");
        SuitProbeCheck(hp2 > 400 && hp2 < 500 && en2 <= 0.1f, "HeadshotNo50xOneShot");
        SuitProbeCheck(hp2 - hp3 >= 80 && hp2 - hp3 <= 88, "ArmorMin30PctAbsorption");
        healthAfterHits = hp3;
        energyAfterHits = en3;
        step = 4;
    }
    else if (step == 4 && elapsed >= 15.0f)
    {
        CNanoSuit* suit = npc->GetNanoSuit();
        const int hpRegen = npc->GetHealth();
        const float enRegen = suit ? suit->GetSuitEnergy() : 0.0f;
        CryLogAlways("[CrysisCoop] AISUIT server regen hp=%d (was %d) energy=%.1f (was %.1f)",
            hpRegen, healthAfterHits, enRegen, energyAfterHits);
        SuitProbeCheck(enRegen > energyAfterHits + 20.0f, "ArmorEnergyRegen");
        SuitProbeCheck(hpRegen > healthAfterHits + 20, "SuitHealthRegen");
        RunSuitModeLua("NK_Suit_1", "BasicAI.SuitMode.SUIT_CLOAK");
        step = 5;
    }
    else if (step == 5 && elapsed >= 18.0f)
    {
        HitInfo kill;
        kill.shooterId = players[0]->GetEntityId();
        kill.targetId = npcEntity->GetId();
        kill.weaponId = players[0]->GetEntityId();
        kill.damage = 9999.0f;
        kill.type = rules.GetHitTypeId("event");
        kill.pos = npcEntity->GetWorldPos();
        kill.dir = Vec3(0, 1, 0);
        rules.ServerHit(kill);
        CNanoSuit* suit = npc->GetNanoSuit();
        CryLogAlways("[CrysisCoop] AISUIT server killed hp=%d cloak=%d", npc->GetHealth(),
            (suit && suit->GetCloak()->IsActive()) ? 1 : 0);
        SuitProbeCheck(npc->GetHealth() <= 0 && (!suit || !suit->GetCloak()->IsActive()), "DeathUncloaksServer");
        step = 6;
    }
    else if (step == 6 && elapsed >= 21.0f)
    {
        CryLogAlways("[CrysisCoop] AISUIT server done");
        step = 7;
    }
}

namespace
{
constexpr TSynchedKey ReactorPhaseKey = 32069;
constexpr TSynchedKey ReactorNonHostKey = 32070;

void ReactorCheck(bool passed, const char* name)
{
    CryLogAlways("[CrysisCoop] REACTOR check name=%s passed=%d", name, passed ? 1 : 0);
}

string LuaEntityState(IEntity* entity)
{
    if (!entity || !entity->GetScriptTable()) return "";
    const char* state = "";
    IScriptSystem* scripts = gEnv->pScriptSystem;
    if (scripts->BeginCall(entity->GetScriptTable(), "GetState"))
    {
        scripts->PushFuncParam(entity->GetScriptTable());
        scripts->EndCall(state);
    }
    return state ? state : "";
}

int LuaCanUse(IEntity* entity)
{
    if (!entity || !entity->GetScriptTable()) return -1;
    int canUse = -1;
    IScriptSystem* scripts = gEnv->pScriptSystem;
    if (scripts->BeginCall(entity->GetScriptTable(), "CoopCanUse"))
    {
        scripts->PushFuncParam(entity->GetScriptTable());
        scripts->EndCall(canUse);
    }
    return canUse;
}
}

void UpdateReactorProbe(CCoopRules& rules)
{
    static const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_reactorprobe");
    if (!arg) return;
    auto* game = static_cast<CCoopGame*>(g_pGame);
    auto* framework = g_pGame->GetIGameFramework();
    auto* actors = framework->GetIActorSystem();
    const float now = gEnv->pTimer->GetCurrTime();
    static const char* const RodNames[3] = { "rod_02", "rod_06", "rod_09" };

    if (!gEnv->bServer)
    {
        IActor* local = framework->GetClientActor();
        if (!local || !game->GetSynchedStorage()) return;
        int phase = 0, nonHostRole = 0;
        game->GetSynchedStorage()->GetGlobalValue(ReactorPhaseKey, phase);
        game->GetSynchedStorage()->GetGlobalValue(ReactorNonHostKey, nonHostRole);
        if (!phase || !nonHostRole) return;

        const char* myName = local->GetEntity()->GetName();
        const bool isNonHost = (nonHostRole == 1) ? (strcmp(myName, "Nomad") == 0) : (strcmp(myName, "Nomad") != 0);
        if (CNanoSuit* suit = static_cast<CPlayer*>(local)->GetNanoSuit())
        {
            const ENanoMode want = isNonHost ? NANOMODE_STRENGTH : NANOMODE_DEFENSE;
            if (phase >= 1 && suit->GetMode() != want)
                suit->SetMode(want);
        }
        static int rodSent = 0;
        static float nextUseAt = 0.0f;
        if (phase == 2 && isNonHost && rodSent < 3 && now >= nextUseAt)
        {
            if (IEntity* rod = gEnv->pEntitySystem->FindEntityByName(RodNames[rodSent]))
            {
                SmartScriptTable req(gEnv->pScriptSystem);
                req->SetValue("id", ScriptHandle(rod->GetId()));
                req->SetValue("index", 2);
                rules.GetEntity()->GetScriptTable()->SetValue("coopUseRequest", req);
                CryLogAlways("[CrysisCoop] REACTOR client use player=%s rod=%s", local->GetEntity()->GetName(), RodNames[rodSent]);
                ++rodSent;
                nextUseAt = now + 0.8f;
            }
        }
        static bool loggedFinal = false;
        if (phase == 3 && !loggedFinal)
        {
            loggedFinal = true;
            float z[3] = { 999.0f, 999.0f, 999.0f };
            for (int i = 0; i < 3; ++i)
                if (IEntity* rod = gEnv->pEntitySystem->FindEntityByName(RodNames[i]))
                    z[i] = rod->GetWorldPos().z;
            CryLogAlways("[CrysisCoop] REACTOR client rods player=%s z0=%.3f z1=%.3f z2=%.3f",
                local->GetEntity()->GetName(), z[0], z[1], z[2]);
        }
        return;
    }

    static float seenAt = -1.0f;
    static float stepAt = -1.0f;
    static int step = 0;
    std::vector<CPlayer*> players;
    IActorIteratorPtr it = actors->CreateActorIterator();
    while (IActor* actor = it->Next())
        if (actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode())
            players.push_back(static_cast<CPlayer*>(actor));
    if (players.size() < 2) return;
    std::sort(players.begin(), players.end(), [](CPlayer* a, CPlayer* b) { return a->GetChannelId() < b->GetChannelId(); });

    if (seenAt < 0.0f) seenAt = now;
    if (now - seenAt < 4.0f) return;

    IEntity* gate = gEnv->pEntitySystem->FindEntityByName("in_reactor_room");
    IEntity* scram = gEnv->pEntitySystem->FindEntityByName("animObject_SCRAM_button");
    IEntity* rods[3] = {
        gEnv->pEntitySystem->FindEntityByName("rod_02"),
        gEnv->pEntitySystem->FindEntityByName("rod_06"),
        gEnv->pEntitySystem->FindEntityByName("rod_09")
    };
    if (!gate || !scram || !rods[0] || !rods[1] || !rods[2]) return;

    if (step == 0)
    {
        if (gEnv->pMovieSystem)
            if (IAnimSequence* seq = gEnv->pMovieSystem->FindSequence("cine_1_flightdeck"))
                if (gEnv->pMovieSystem->IsPlaying(seq))
                    gEnv->pMovieSystem->AbortSequence(seq, false);
        for (CPlayer* p : players)
            if (CNanoSuit* s = p->GetNanoSuit()) s->SetInvulnerability(true);
        const int nonHostRole = strcmp(players[1]->GetEntity()->GetName(), "Nomad") == 0 ? 1 : 2;
        game->GetServerSynchedStorage()->SetGlobalValue(ReactorNonHostKey, nonHostRole);
        // Step 1: only host enters in_reactor_room; non-host stays outside in corridor.
        rules.MovePlayer(players[0], Vec3(1512.5f, 1739.875f, 103.35f), Ang3(ZERO));
        rules.MovePlayer(players[1], Vec3(1515.0f, 1737.5f, 103.35f), Ang3(ZERO));
        CryLogAlways("[CrysisCoop] REACTOR server step=1 host=%s(ch=%u) client=%s(ch=%u)",
            players[0]->GetEntity()->GetName(), players[0]->GetChannelId(),
            players[1]->GetEntity()->GetName(), players[1]->GetChannelId());
        stepAt = now;
        step = 1;
    }
    else if (step == 1 && now - stepAt >= 3.0f)
    {
        const string state = LuaEntityState(gate);
        const int scramUse = LuaCanUse(scram);
        CryLogAlways("[CrysisCoop] REACTOR server alone gateState=%s scramCanUse=%d", state.c_str(), scramUse);
        ReactorCheck(state == "Empty", "TeamGateHoldsAlone");
        ReactorCheck(scramUse == 0, "ScramLockedAlone");
        // Now non-host enters in_reactor_room as well.
        rules.MovePlayer(players[1], Vec3(1512.5f, 1739.875f, 103.35f), Ang3(ZERO));
        stepAt = now;
        step = 2;
    }
    else if (step == 2 && (LuaEntityState(gate) != "Empty" || now - stepAt >= 5.0f))
    {
        const string state = LuaEntityState(gate);
        CryLogAlways("[CrysisCoop] REACTOR server team gateState=%s", state.c_str());
        ReactorCheck(state != "Empty", "TeamGateFiresWithTeam");
        // Move both players beside the 3 jammed rods in the reactor core.
        rules.MovePlayer(players[0], Vec3(1503.2f, 1743.4f, 104.05f), Ang3(ZERO));
        rules.MovePlayer(players[1], Vec3(1503.4f, 1743.2f, 104.05f), Ang3(ZERO));
        game->GetServerSynchedStorage()->SetGlobalValue(ReactorPhaseKey, 1);
        stepAt = now;
        step = 3;
    }
    else if (step == 3)
    {
        CNanoSuit* s0 = players[0]->GetNanoSuit();
        CNanoSuit* s1 = players[1]->GetNanoSuit();
        const bool modesReady = s0 && s1 && s0->GetMode() == NANOMODE_DEFENSE && s1->GetMode() == NANOMODE_STRENGTH;
        if (!modesReady && now - stepAt < 8.0f) return;
        CryLogAlways("[CrysisCoop] REACTOR server modes host=%d client=%d",
            s0 ? int(s0->GetMode()) : -1, s1 ? int(s1->GetMode()) : -1);
        ReactorCheck(modesReady, "HostDefenseClientStrength");
        game->GetServerSynchedStorage()->SetGlobalValue(ReactorPhaseKey, 2);
        stepAt = now;
        step = 4;
    }
    else if (step == 4)
    {
        float z[3] = { rods[0]->GetWorldPos().z, rods[1]->GetWorldPos().z, rods[2]->GetWorldPos().z };
        bool tokenTrue = false;
        if (IGameTokenSystem* tokens = framework->GetIGameTokenSystem())
            if (IGameToken* tok = tokens->FindToken("Level.AB2.Player_Lowers_Rods"))
                tokenTrue = stricmp(tok->GetValueAsString(), "true") == 0;
        const bool lowered = z[0] < 103.0f && z[1] < 103.0f && z[2] < 103.0f;
        if ((!lowered || !tokenTrue) && now - stepAt < 15.0f) return;
        CryLogAlways("[CrysisCoop] REACTOR server rods z0=%.3f z1=%.3f z2=%.3f token=%d",
            z[0], z[1], z[2], tokenTrue ? 1 : 0);
        ReactorCheck(lowered, "ServerRodsLowered");
        ReactorCheck(tokenTrue, "ObjectiveTokenSet");
        game->GetServerSynchedStorage()->SetGlobalValue(ReactorPhaseKey, 3);
        stepAt = now;
        step = 5;
    }
    else if (step == 5 && now - stepAt >= 3.0f)
    {
        CryLogAlways("[CrysisCoop] REACTOR server done");
        step = 6;
    }
}

namespace
{
constexpr TSynchedKey ExodusPhaseKey = 32071;

void ExodusCheck(bool passed, const char* name)
{
    CryLogAlways("[CrysisCoop] EXODUSLTV check name=%s passed=%d", name, passed ? 1 : 0);
}

string GameTokenStr(IGameFramework* framework, const char* name)
{
    if (IGameTokenSystem* tokens = framework->GetIGameTokenSystem())
        if (IGameToken* tok = tokens->FindToken(name))
            return tok->GetValueAsString();
    return "";
}

void SetGameTokenVal(IGameFramework* framework, const char* name, const char* val)
{
    if (IGameTokenSystem* tokens = framework->GetIGameTokenSystem())
        tokens->SetOrCreateToken(name, TFlowInputData(string(val)));
}
}

void UpdateExodusLtvProbe(CCoopRules& rules)
{
    static const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_exodusltvprobe");
    if (!arg) return;
    auto* game = static_cast<CCoopGame*>(g_pGame);
    auto* framework = g_pGame->GetIGameFramework();
    auto* actors = framework->GetIActorSystem();
    auto* vehicles = framework->GetIVehicleSystem();
    const float now = gEnv->pTimer->GetCurrTime();

    if (!gEnv->bServer)
    {
        IActor* local = framework->GetClientActor();
        if (!local || !game->GetSynchedStorage()) return;
        int phase = 0;
        game->GetSynchedStorage()->GetGlobalValue(ExodusPhaseKey, phase);
        static int lastLoggedPhase = 0;
        static bool sentExit = false;
        if (phase != lastLoggedPhase && (phase == 2 || phase == 4 || phase == 6))
        {
            lastLoggedPhase = phase;
            IVehicle* veh = local->GetLinkedVehicle();
            IVehicleSeat* seat = veh ? veh->GetSeatForPassenger(local->GetEntityId()) : nullptr;
            IActionFilter* filter = g_pGame->Actions().FilterVehicleNoSeatChangeAndExit();
            const int physType = local->GetEntity()->GetPhysics() ? int(local->GetEntity()->GetPhysics()->GetType()) : -1;
            CryLogAlways("[CrysisCoop] EXODUSLTV client phase=%d name=%s linked=%s seat=%d filter=%d phys=%d",
                phase, local->GetEntity()->GetName(), veh ? veh->GetEntity()->GetName() : "none",
                seat ? int(seat->GetSeatId()) : 0, filter && filter->Enabled() ? 1 : 0, physType);
        }
        if (phase == 5 && !sentExit)
        {
            sentExit = true;
            if (IVehicle* veh = local->GetLinkedVehicle())
            {
                CryLogAlways("[CrysisCoop] EXODUSLTV client exitRequest name=%s vehicle=%s",
                    local->GetEntity()->GetName(), veh->GetEntity()->GetName());
                veh->OnAction(eVAI_Exit, eAAM_OnPress, 1.0f, local->GetEntityId());
            }
        }
        return;
    }

    static float seenAt = -1.0f;
    static float stepAt = -1.0f;
    static int step = 0;
    static Vec3 ltvStartPos(ZERO);
    std::vector<CPlayer*> players;
    IActorIteratorPtr it = actors->CreateActorIterator();
    while (IActor* actor = it->Next())
        if (actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode())
            players.push_back(static_cast<CPlayer*>(actor));
    if (players.size() < 4) return;
    std::sort(players.begin(), players.end(), [](CPlayer* a, CPlayer* b) { return a->GetChannelId() < b->GetChannelId(); });

    if (seenAt < 0.0f) seenAt = now;
    if (now - seenAt < 4.0f) return;

    IEntity* ltvEnt = gEnv->pEntitySystem->FindEntityByName("AB2_Prophet_LTV");
    IEntity* prophetEnt = gEnv->pEntitySystem->FindEntityByName("Squadmate_Barnes");
    IVehicle* ltv = ltvEnt ? vehicles->GetVehicle(ltvEnt->GetId()) : nullptr;
    if (!ltvEnt || !prophetEnt || !ltv) return;

    if (step == 0)
    {
        for (CPlayer* p : players)
            if (CNanoSuit* s = p->GetNanoSuit()) s->SetInvulnerability(true);
        ltvStartPos = ltvEnt->GetWorldPos();
        for (size_t i = 0; i < players.size(); ++i)
            rules.MovePlayer(players[i], ltvStartPos + Vec3(5.0f + float(i) * 1.5f, -4.0f, 1.0f), Ang3(ZERO));
        // Place Prophet close to his LTV and complete the Hillside Cafe waves so AB2_Barnes_rides_LTV_1 runs.
        prophetEnt->SetPos(ltvStartPos + Vec3(-6.0f, -2.0f, 0.5f));
        SetGameTokenVal(framework, "Level.AB1HillSideCafe.AlienWavesLeft", "0");
        CryLogAlways("[CrysisCoop] EXODUSLTV server step=0 players=%u ltv=%.1f,%.1f,%.1f",
            unsigned(players.size()), ltvStartPos.x, ltvStartPos.y, ltvStartPos.z);
        stepAt = now;
        step = 1;
    }
    else if (step == 1 && now - stepAt >= 2.0f)
    {
        // Partial boarding + driver seat contention:
        // P0 (FirstPlayer) sits in Seat 2 (gunner), P1 sits in Seat 1 (driver, blocking Prophet!), P2 & P3 stay outside.
        if (IVehicleSeat* s2 = ltv->GetSeatById(2)) s2->Enter(players[0]->GetEntityId(), false);
        if (IVehicleSeat* s1 = ltv->GetSeatById(1)) s1->Enter(players[1]->GetEntityId(), false);
        CryLogAlways("[CrysisCoop] EXODUSLTV server step=1 seated P0=seat2 P1=seat1(blocking) P2,P3=outside");
        stepAt = now;
        step = 2;
    }
    else if (step == 2)
    {
        IVehicleSeat* s1 = ltv->GetSeatById(1);
        const bool prophetIn = s1 && s1->GetPassenger() == prophetEnt->GetId();
        const bool p1Moved = players[1]->GetLinkedVehicle() == ltv && ltv->GetSeatForPassenger(players[1]->GetEntityId()) &&
            !ltv->GetSeatForPassenger(players[1]->GetEntityId())->IsDriver();
        if ((!prophetIn || !p1Moved) && now - stepAt < 25.0f) return;
        const string gunnerTok = GameTokenStr(framework, "Level.AB2.PlayerInGunnerSeat");
        const string rideTok = GameTokenStr(framework, "Level.AB2.LTVRideActive");
        const string barnesTok = GameTokenStr(framework, "Level.AB2.BarnesInLTV");
        CryLogAlways("[CrysisCoop] EXODUSLTV server step=2 prophetIn=%d p1Moved=%d barnes=%s gunner=%s ride=%s",
            prophetIn ? 1 : 0, p1Moved ? 1 : 0, barnesTok.c_str(), gunnerTok.c_str(), rideTok.c_str());
        ExodusCheck(prophetIn && p1Moved && barnesTok == "1", "ProphetVacatedDriverSeat");
        ExodusCheck(gunnerTok != "1" && stricmp(rideTok.c_str(), "true") != 0, "HoldsUntilAllAboard");
        // Now test higher->lower seat transfer (Seat 3 -> Seat 2) for P0, and non-host gunner seating.
        // Exit P0 & P1 first so we can place P0 in Seat 3 cleanly.
        if (IVehicleSeat* cur = ltv->GetSeatForPassenger(players[0]->GetEntityId())) cur->Exit(false, true);
        if (IVehicleSeat* cur = ltv->GetSeatForPassenger(players[1]->GetEntityId())) cur->Exit(false, true);
        stepAt = now;
        step = 3;
    }
    else if (step == 3 && now - stepAt >= 0.6f)
    {
        if (IVehicleSeat* s3 = ltv->GetSeatById(3)) s3->Enter(players[0]->GetEntityId(), false);
        if (IVehicleSeat* s4 = ltv->GetSeatById(4)) s4->Enter(players[2]->GetEntityId(), false);
        if (IVehicleSeat* s5 = ltv->GetSeatById(5)) s5->Enter(players[3]->GetEntityId(), false);
        stepAt = now;
        step = 4;
    }
    else if (step == 4 && now - stepAt >= 0.6f)
    {
        // Trigger staged 3 -> 2 transfer for P0 (the exact direction that used to unlink & stick clients).
        const bool ok = rules.TransferPlayerSeat(players[0]->GetEntityId(), ltv, 2);
        CryLogAlways("[CrysisCoop] EXODUSLTV server step=4 transfer P0 3->2 ok=%d", ok ? 1 : 0);
        stepAt = now;
        step = 5;
    }
    else if (step == 5 && now - stepAt >= 1.5f)
    {
        IVehicleSeat* p0Seat = ltv->GetSeatForPassenger(players[0]->GetEntityId());
        const bool p0In2 = p0Seat && p0Seat->GetSeatId() == 2;
        ExodusCheck(p0In2, "StagedTransfer3To2Server");
        game->GetServerSynchedStorage()->SetGlobalValue(ExodusPhaseKey, 2);
        stepAt = now;
        step = 6;
    }
    else if (step == 6 && now - stepAt >= 1.0f)
    {
        // Move P0 back to Seat 3 and put P1 (non-host!) into Seat 2 so all 4 players are aboard with non-host gunner.
        rules.TransferPlayerSeat(players[0]->GetEntityId(), ltv, 3);
        stepAt = now;
        step = 7;
    }
    else if (step == 7 && now - stepAt >= 1.0f)
    {
        if (IVehicleSeat* s2 = ltv->GetSeatById(2)) s2->Enter(players[1]->GetEntityId(), false);
        CryLogAlways("[CrysisCoop] EXODUSLTV server step=7 all 4 aboard: P1=seat2(gunner), P0=seat3, P2=seat4, P3=seat5");
        stepAt = now;
        step = 8;
    }
    else if (step == 8)
    {
        const string gunnerTok = GameTokenStr(framework, "Level.AB2.PlayerInGunnerSeat");
        const string rideTok = GameTokenStr(framework, "Level.AB2.LTVRideActive");
        const float moved = ltvEnt->GetWorldPos().GetDistance(ltvStartPos);
        const bool rideStarted = stricmp(rideTok.c_str(), "true") == 0;
        if ((!rideStarted || moved < 15.0f) && now - stepAt < 50.0f) return;
        int aboard = 0;
        for (CPlayer* p : players) if (p->GetLinkedVehicle() == ltv) ++aboard;
        CryLogAlways("[CrysisCoop] EXODUSLTV server step=8 gunner=%s ride=%s moved=%.1f aboard=%d/4",
            gunnerTok.c_str(), rideTok.c_str(), moved, aboard);
        ExodusCheck(gunnerTok == "1", "NonHostGunnerSetsToken");
        ExodusCheck(rideStarted && moved >= 15.0f && aboard == 4, "RideStartsWithAllFourAboard");
        game->GetServerSynchedStorage()->SetGlobalValue(ExodusPhaseKey, 4);
        stepAt = now;
        step = 9;
    }
    else if (step == 9 && now - stepAt >= 1.5f)
    {
        // End the ride so AB2_Barnes_stops_LTV disables vehicle_no_seat_change_and_exit and unloads Prophet.
        SetGameTokenVal(framework, "Level.AB2.LTVRideOver", "1");
        CryLogAlways("[CrysisCoop] EXODUSLTV server step=9 triggered LTVRideOver=1");
        stepAt = now;
        step = 10;
    }
    else if (step == 10 && now - stepAt >= 2.0f)
    {
        // Ask all 4 clients to exit via their own client-side eVAI_Exit input.
        game->GetServerSynchedStorage()->SetGlobalValue(ExodusPhaseKey, 5);
        stepAt = now;
        step = 11;
    }
    else if (step == 11 && now - stepAt >= 3.0f)
    {
        int exited = 0;
        for (CPlayer* p : players)
        {
            const bool out = !p->GetLinkedVehicle();
            const bool living = p->GetEntity()->GetPhysics() && p->GetEntity()->GetPhysics()->GetType() == PE_LIVING;
            if (out && living) ++exited;
            CryLogAlways("[CrysisCoop] EXODUSLTV server final player=%s linked=%d phys=%d",
                p->GetEntity()->GetName(), p->GetLinkedVehicle() ? 1 : 0,
                p->GetEntity()->GetPhysics() ? int(p->GetEntity()->GetPhysics()->GetType()) : -1);
        }
        ExodusCheck(exited == 4, "AllFourExitedCleanlyServer");
        game->GetServerSynchedStorage()->SetGlobalValue(ExodusPhaseKey, 6);
        stepAt = now;
        step = 12;
    }
    else if (step == 12 && now - stepAt >= 2.0f)
    {
        CryLogAlways("[CrysisCoop] EXODUSLTV server done");
        step = 13;
    }
}

namespace
{
constexpr TSynchedKey TodProbePhaseKey = 32072;
constexpr TSynchedKey TodProbeSkipKey = 32073;

void TodCheck(bool passed, const char* name, int role)
{
    CryLogAlways("[CrysisCoop] TODPROBE check role=%d name=%s passed=%d", role, name, passed ? 1 : 0);
}

float ReadFogDensity(ITimeOfDay* time)
{
    if (!time) return -1.0f;
    const int count = time->GetVariableCount();
    for (int i = 0; i < count; ++i)
    {
        ITimeOfDay::SVariableInfo var = {};
        if (time->GetVariableInfo(i, var) && var.name && strcmp(var.name, "Volumetric fog: Global density") == 0)
            return var.fValue[0];
    }
    return -1.0f;
}

void PlaceTodTeam(CCoopRules& rules, IActorSystem* actors, const Vec3& pos, bool rayDown)
{
    int index = 0;
    IActorIteratorPtr it = actors->CreateActorIterator();
    while (IActor* actor = it->Next())
    {
        if (!actor->IsPlayer() || actor->GetHealth() <= 0 || static_cast<CActor*>(actor)->GetSpectatorMode()) continue;
        Vec3 stand = pos + Vec3(index++ * 1.2f, 0.0f, 0.0f);
        if (rayDown)
        {
            ray_hit hit;
            IPhysicalEntity* skip = actor->GetEntity()->GetPhysics();
            if (gEnv->pPhysicalWorld->RayWorldIntersection(stand, Vec3(0, 0, -60), ent_terrain | ent_static,
                rwi_stop_at_pierceable, &hit, 1, &skip, 1))
                stand = hit.pt + Vec3(0, 0, 0.2f);
        }
        rules.MovePlayer(static_cast<CActor*>(actor), stand, Ang3(0, 0, 0));
    }
}
}

void UpdateTodProbe(CCoopRules& rules)
{
    static const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_todprobe");
    if (!arg) return;
    auto* game = static_cast<CCoopGame*>(g_pGame);
    auto* framework = g_pGame->GetIGameFramework();
    auto* actors = framework->GetIActorSystem();
    ITimeOfDay* time = gEnv->p3DEngine ? gEnv->p3DEngine->GetTimeOfDay() : nullptr;
    if (!time) return;
    ITimeOfDay::SAdvancedInfo info = {};
    time->GetAdvancedInfo(info);
    if (gEnv->bServer) rules.MissionClock(info);
    const float hour = time->GetTime();
    const float now = gEnv->pTimer->GetCurrTime();

    if (!gEnv->bServer)
    {
        IActor* local = framework->GetClientActor();
        auto* storage = game->GetSynchedStorage();
        if (!local || !storage) return;
        const int role = local->GetChannelId() ? int(local->GetChannelId()) : 1;
        int phase = 0, skipReq = 0;
        storage->GetGlobalValue(TodProbePhaseKey, phase);
        storage->GetGlobalValue(TodProbeSkipKey, skipReq);

        static int lastSkipReq = 0;
        static float nextSkipTry = 0.0f;
        if (skipReq > lastSkipReq && now >= nextSkipTry)
        {
            SInputEvent ev;
            ev.keyId = eKI_F5;
            ev.state = eIS_Pressed;
            const bool accepted = rules.OnInputEvent(ev);
            CryLogAlways("[CrysisCoop] TODPROBE client role=%d skipReq=%d accepted=%d time=%.4f speed=%.5f",
                role, skipReq, accepted ? 1 : 0, hour, info.fAnimSpeed);
            if (accepted) lastSkipReq = skipReq;
            else nextSkipTry = now + 0.5f;
        }

        static int lastPhase = -1;
        static float lastHour = -1.0f;
        static float aztecMaxJump = 0.0f, boatMaxJump = 0.0f;
        static float boatMinHour = 99.0f, boatMaxHour = 0.0f;
        static float fogAt950 = -1.0f, fogCleared = -1.0f;
        static bool reported = false;

        if (phase != lastPhase)
        {
            lastPhase = phase;
            lastHour = hour;
            if (phase == 2) aztecMaxJump = 0.0f;
            if (phase == 5) { boatMaxJump = 0.0f; boatMinHour = hour; boatMaxHour = hour; }
            CryLogAlways("[CrysisCoop] TODPROBE client role=%d phase=%d time=%.4f speed=%.5f fog=%.4f",
                role, phase, hour, info.fAnimSpeed, ReadFogDensity(time));
        }
        else if (lastHour >= 0.0f)
        {
            const float jump = fabs_tpl(hour - lastHour);
            if (phase == 2 && jump > aztecMaxJump) aztecMaxJump = jump;
            if (phase == 5)
            {
                if (jump > boatMaxJump) boatMaxJump = jump;
                if (hour < boatMinHour) boatMinHour = hour;
                if (hour > boatMaxHour) boatMaxHour = hour;
            }
            if ((phase == 2 || phase == 5) && jump > 0.05f)
                CryLogAlways("[CrysisCoop] TODPROBE client JUMP role=%d phase=%d from=%.4f to=%.4f speed=%.5f",
                    role, phase, lastHour, hour, info.fAnimSpeed);
            lastHour = hour;
        }
        if (phase == 4 && hour >= 9.45f && fogAt950 < 0.0f)
        {
            fogAt950 = ReadFogDensity(time);
            CryLogAlways("[CrysisCoop] TODPROBE client role=%d fogAt950=%.4f time=%.4f", role, fogAt950, hour);
        }
        if (phase == 5 && hour >= 10.05f && fogCleared < 0.0f)
        {
            fogCleared = ReadFogDensity(time);
            CryLogAlways("[CrysisCoop] TODPROBE client role=%d fogCleared=%.4f time=%.4f", role, fogCleared, hour);
        }
        if (phase == 6 && !reported)
        {
            reported = true;
            if (fogCleared < 0.0f) fogCleared = ReadFogDensity(time);
            CryLogAlways("[CrysisCoop] TODPROBE client summary role=%d aztecMaxJump=%.4f boatMaxJump=%.4f boatRange=%.4f-%.4f fogAt950=%.4f fogCleared=%.4f finalTime=%.4f",
                role, aztecMaxJump, boatMaxJump, boatMinHour, boatMaxHour, fogAt950, fogCleared, hour);
            TodCheck(aztecMaxJump < 0.05f, "ClientAztecNoJump", role);
            TodCheck(boatMaxJump < 0.05f && boatMinHour >= 9.45f, "ClientBoatNoJump", role);
            TodCheck(fogAt950 >= 0.40f && fogCleared >= 0.0f && fogCleared <= 0.05f, "ClientFogPeaksAndClears", role);
            TodCheck(hour >= 10.05f, "ClientReachedMorning", role);
        }
        return;
    }

    auto* storage = game->GetServerSynchedStorage();
    if (!storage) return;
    static int step = 0;
    static float stepAt = -1.0f;
    static int skipSeq = 0;
    auto& intro = game->Intro();

    if (step == 0)
    {
        if (intro.Stage() < 0) return;
        if (stepAt < 0.0f) stepAt = now;
        if (now - stepAt < 3.0f) return;
        storage->SetGlobalValue(TodProbeSkipKey, ++skipSeq);
        CryLogAlways("[CrysisCoop] TODPROBE server step=0 skip opening stage=%d", intro.Stage());
        stepAt = now;
        step = 1;
    }
    else if (step == 1)
    {
        if (intro.BlocksGameplay()) { stepAt = now; return; }
        if (now - stepAt < 2.0f) return;
        if (hour < 5.70f && now - stepAt < 8.0f) return;
        CryLogAlways("[CrysisCoop] TODPROBE server step=1 post-splash time=%.4f speed=%.5f", hour, info.fAnimSpeed);
        TodCheck(fabs_tpl(hour - 5.78f) < 0.03f && fabs_tpl(info.fAnimSpeed) < 0.0001f, "WaterSplash578", 0);
        storage->SetGlobalValue(TodProbePhaseKey, 1);
        stepAt = now;
        step = 2;
    }
    else if (step == 2 && now - stepAt >= 10.0f)
    {
        // 10 s idle at 5.78, speed=0 so client m_timeOfDayTargetAt ages before Aztec starts 0.005.
        PlaceTodTeam(rules, actors, Vec3(1545.0f, 2370.2f, 107.2f), false);
        CryLogAlways("[CrysisCoop] TODPROBE server step=2 entered Start_cine_3_Shape time=%.4f", hour);
        stepAt = now;
        step = 3;
    }
    else if (step == 3)
    {
        const bool started = stricmp(GameTokenStr(framework, "Cinematics.Island.cine_3_started").c_str(), "true") == 0;
        if (!started && now - stepAt < 15.0f) return;
        if (now - stepAt < 3.0f) return;
        storage->SetGlobalValue(TodProbePhaseKey, 2);
        CryLogAlways("[CrysisCoop] TODPROBE server step=3 cine_3_started=%d arming phase=2 time=%.4f", started ? 1 : 0, hour);
        stepAt = now;
        step = 4;
    }
    else if (step == 4 && now - stepAt >= 1.0f)
    {
        storage->SetGlobalValue(TodProbeSkipKey, ++skipSeq);
        CryLogAlways("[CrysisCoop] TODPROBE server step=4 skip cine_3");
        stepAt = now;
        step = 5;
    }
    else if (step == 5)
    {
        if (info.fAnimSpeed < 0.0045f && now - stepAt < 15.0f) return;
        CryLogAlways("[CrysisCoop] TODPROBE server step=5 post-aztec time=%.4f speed=%.5f", hour, info.fAnimSpeed);
        TodCheck(fabs_tpl(info.fAnimSpeed - 0.005f) < 0.0005f, "AztecStarts005", 0);
        stepAt = now;
        step = 6;
    }
    else if (step == 6 && now - stepAt >= 6.0f)
    {
        CryLogAlways("[CrysisCoop] TODPROBE server step=6 aztec run time=%.4f speed=%.5f", hour, info.fAnimSpeed);
        TodCheck(hour >= 5.80f, "AztecClockAdvances", 0);
        storage->SetGlobalValue(TodProbePhaseKey, 3);
        PlaceTodTeam(rules, actors, Vec3(1520.0f, 2642.0f, 150.0f), true);
        CryLogAlways("[CrysisCoop] TODPROBE server step=6 entered VistaView");
        stepAt = now;
        step = 7;
    }
    else if (step == 7)
    {
        const string vista = GameTokenStr(framework, "Level.Tutorial.Reached_vista");
        if ((vista != "1" || fabs_tpl(info.fAnimSpeed - 0.003f) > 0.0005f) && now - stepAt < 30.0f) return;
        CryLogAlways("[CrysisCoop] TODPROBE server step=7 vista=%s time=%.4f speed=%.5f", vista.c_str(), hour, info.fAnimSpeed);
        TodCheck(vista == "1" && fabs_tpl(info.fAnimSpeed - 0.003f) < 0.0005f, "VistaSets003", 0);
        stepAt = now;
        step = 8;
    }
    else if (step == 8 && now - stepAt >= 4.0f)
    {
        storage->SetGlobalValue(TodProbePhaseKey, 4);
        PlaceTodTeam(rules, actors, Vec3(1342.06f, 3499.98f, 160.8f), false);
        CryLogAlways("[CrysisCoop] TODPROBE server step=8 entered cine_6_shape time=%.4f", hour);
        stepAt = now;
        step = 9;
    }
    else if (step == 9)
    {
        if ((hour < 9.45f || fabs_tpl(info.fAnimSpeed) > 0.0001f) && now - stepAt < 20.0f) return;
        CryLogAlways("[CrysisCoop] TODPROBE server step=9 boat triggered time=%.4f speed=%.5f", hour, info.fAnimSpeed);
        TodCheck(fabs_tpl(hour - 9.50f) < 0.03f && fabs_tpl(info.fAnimSpeed) < 0.0001f, "BoatSets950", 0);
        stepAt = now;
        step = 10;
    }
    else if (step == 10 && now - stepAt >= 14.0f)
    {
        // Arm phase 5 before skipping cine_6: 15 s idle at 9.50 makes 0.02 * 15 = 0.30 > 0.10 without re-anchoring.
        storage->SetGlobalValue(TodProbePhaseKey, 5);
        CryLogAlways("[CrysisCoop] TODPROBE server step=10 armed phase=5 time=%.4f", hour);
        stepAt = now;
        step = 11;
    }
    else if (step == 11 && now - stepAt >= 1.0f)
    {
        storage->SetGlobalValue(TodProbeSkipKey, ++skipSeq);
        CryLogAlways("[CrysisCoop] TODPROBE server step=11 skip cine_6");
        stepAt = now;
        step = 12;
    }
    else if (step == 12)
    {
        if (info.fAnimSpeed < 0.018f && now - stepAt < 15.0f) return;
        CryLogAlways("[CrysisCoop] TODPROBE server step=12 post-boat time=%.4f speed=%.5f", hour, info.fAnimSpeed);
        TodCheck(fabs_tpl(info.fAnimSpeed - 0.02f) < 0.001f, "BoatStarts002", 0);
        stepAt = now;
        step = 13;
    }
    else if (step == 13)
    {
        if (hour < 10.08f && now - stepAt < 45.0f) return;
        CryLogAlways("[CrysisCoop] TODPROBE server step=13 fog cleared time=%.4f speed=%.5f", hour, info.fAnimSpeed);
        TodCheck(hour >= 10.05f, "BoatClearsFogPast1001", 0);
        storage->SetGlobalValue(TodProbePhaseKey, 6);
        stepAt = now;
        step = 14;
    }
    else if (step == 14 && now - stepAt >= 3.0f)
    {
        CryLogAlways("[CrysisCoop] TODPROBE server done");
        step = 15;
    }
}

void UpdateTransitionProbe(CCoopRules& rules)
{
    static const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_transitionprobe");
    if (!arg) return;
    auto* framework = g_pGame->GetIGameFramework();
    ILevel* level = framework->GetILevelSystem()->GetCurrentLevel();
    if (!level || !level->GetLevelInfo()) return;
    const char* levelName = level->GetLevelInfo()->GetName();
    const float now = gEnv->pTimer->GetCurrTime();

    if (!gEnv->bServer)
    {
        static string lastLevel;
        static bool reported = false;
        if (lastLevel != levelName) { lastLevel = levelName; reported = false; }
        IActor* local = framework->GetClientActor();
        if (!reported && local && local->GetHealth() > 0 && !static_cast<CActor*>(local)->GetSpectatorMode())
        {
            reported = true;
            CryLogAlways("[CrysisCoop] TRANSITIONPROBE client level=%s channel=%u health=%d",
                levelName, local->GetChannelId(), local->GetHealth());
        }
        return;
    }

    static string lastLevel;
    static float readyAt = -1.0f;
    static int step = 0;
    static EntityId npcId = 0;
    static bool ended = false;
    if (lastLevel != levelName)
    {
        lastLevel = levelName;
        readyAt = -1.0f;
        step = 0;
        npcId = 0;
        ended = false;
        CryLogAlways("[CrysisCoop] TRANSITIONPROBE server entered level=%s", levelName);
    }
    if (ended || rules.StartHolding()) return;

    int alive = 0;
    IActorIteratorPtr it = framework->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = it->Next())
        if (actor->IsPlayer() && !static_cast<CActor*>(actor)->GetSpectatorMode() && actor->GetHealth() > 0) ++alive;
    if (readyAt < 0.0f)
    {
        if (alive < 4) return;
        readyAt = now;
        CryLogAlways("[CrysisCoop] TRANSITIONPROBE server ready level=%s alive=%d", levelName, alive);
        return;
    }

    // The profile order a loading client met before the StandUp crash: a living NPC goes
    // Ragdoll, then Sleep, then wakes (CoopSleep.h). Every peer must wake it without StandUp.
    const float elapsed = now - readyAt;
    if (step == 0 && elapsed >= 2.0f)
    {
        step = 1;
        IActorIteratorPtr npcs = framework->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = npcs->Next())
        {
            IPhysicalEntity* physics = actor->GetEntity()->GetPhysics();
            if (actor->IsPlayer() || actor->GetHealth() <= 0 || actor->GetLinkedVehicle() || actor->GetEntity()->IsHidden() ||
                !physics || physics->GetType() != PE_LIVING || strcmp(actor->GetEntity()->GetClass()->GetName(), "Grunt"))
                continue;
            npcId = actor->GetEntityId();
            actor->GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Ragdoll);
            CryLogAlways("[CrysisCoop] TRANSITIONPROBE sleep ragdoll level=%s npc=%s", levelName, actor->GetEntity()->GetName());
            break;
        }
    }
    IActor* npc = npcId ? framework->GetIActorSystem()->GetActor(npcId) : nullptr;
    if (step == 1 && elapsed >= 3.5f)
    {
        step = 2;
        if (npc) npc->GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Sleep);
    }
    if (step == 2 && elapsed >= 5.0f)
    {
        step = 3;
        if (npc)
        {
            npc->GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Alive);
            IPhysicalEntity* physics = npc->GetEntity()->GetPhysics();
            CryLogAlways("[CrysisCoop] TRANSITIONPROBE sleep woke level=%s npc=%s living=%d",
                levelName, npc->GetEntity()->GetName(), physics && physics->GetType() == PE_LIVING ? 1 : 0);
        }
    }

    if (elapsed < 8.0f) return;

    static const char* const NextMap[][2] = {
        { "CoopVillage", "rescue" },
        { "CoopRescue", "harbor" },
        { "CoopHarbor", "tank" },
        { "CoopTank", "mine" },
        { "CoopMine", "core" },
        { "CoopCore", "ice" },
        { "CoopIce", "sphere" },
        { "CoopSphere", "ascension" },
        { "CoopAscension", "fleet" },
    };
    const char* next = nullptr;
    for (const auto& entry : NextMap)
        if (!stricmp(levelName, entry[0])) { next = entry[1]; break; }
    ended = true;
    if (!next)
    {
        CryLogAlways("[CrysisCoop] TRANSITIONPROBE server done level=%s alive=%d", levelName, alive);
        return;
    }
    CryLogAlways("[CrysisCoop] TRANSITIONPROBE server transitioning from=%s to=%s alive=%d", levelName, next, alive);
    rules.StoreTeamInventory();
    rules.EndLevel(next);
}

namespace
{
constexpr TSynchedKey SprayPhaseKey = 32074;
// Onslaught's waterfall spray (waterwall_mist_dummy): ParticleEffect64, the source's
// nearest droplet emitter, and a spot far from all five.
const Vec3 SprayNear(2413.9f, 2846.8f, 194.4f);
const Vec3 SprayFar(2300.0f, 2700.0f, 194.4f);

void SprayCheck(bool passed, const char* name, int role)
{
    CryLogAlways("[CrysisCoop] SPRAYPROBE check role=%d name=%s passed=%d", role, name, passed ? 1 : 0);
}

void PlaceSprayTeam(CCoopRules& rules, const std::vector<CPlayer*>& players, const Vec3& pos)
{
    for (size_t i = 0; i < players.size(); ++i)
    {
        Vec3 stand = pos + Vec3(float(i) * 1.5f, 0.0f, 0.0f);
        ray_hit hit;
        IPhysicalEntity* skip = players[i]->GetEntity()->GetPhysics();
        if (gEnv->pPhysicalWorld->RayWorldIntersection(stand + Vec3(0, 0, 20.0f), Vec3(0, 0, -60.0f), ent_terrain | ent_static,
            rwi_stop_at_pierceable, &hit, 1, &skip, 1))
            stand = hit.pt + Vec3(0, 0, 0.2f);
        rules.MovePlayer(players[i], stand, Ang3(0, 0, 0));
    }
}
}

// -coop_sprayprobe (Onslaught, scripts/spray-test.ps1): each client runs the waterfall
// spray for its own player, and walking near it streams no flow events from the server.
// Phases: 1 the first player by the falls, the second away; 2 swapped; 3 done.
void UpdateSprayProbe(CCoopRules& rules)
{
    static const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_sprayprobe");
    if (!arg) return;
    auto* game = static_cast<CCoopGame*>(g_pGame);
    auto* framework = g_pGame->GetIGameFramework();
    const float now = gEnv->pTimer->GetCurrTime();

    if (!gEnv->bServer)
    {
        auto* local = static_cast<CPlayer*>(framework->GetClientActor());
        auto* storage = game->GetSynchedStorage();
        if (!local || !storage) return;
        const int role = int(local->GetChannelId());
        int phase = 0;
        storage->GetGlobalValue(SprayPhaseKey, phase);
        float drops = 0.0f, rain = 0.0f;
        gEnv->p3DEngine->GetPostEffectParam("WaterDroplets_Amount", drops);
        gEnv->p3DEngine->GetPostEffectParam("RainDrops_Amount", rain);
        static int lastPhase = 0, eventsAt = 0;
        static float maxDrops = -9.0f, maxRain = -9.0f, nextStep = 0.0f;
        static bool forward = false;
        static float phaseDrops[3] = { -9.0f, -9.0f, -9.0f };
        static int nearEvents = -1;
        if (phase != lastPhase)
        {
            const int events = CCoopRules::s_receivedFlowEvents - eventsAt;
            if (lastPhase > 0)
                CryLogAlways("[CrysisCoop] SPRAYPROBE client role=%d phase=%d maxDrops=%.3f lastDrops=%.3f maxRain=%.3f lastRain=%.3f flowEvents=%d pos=%.1f,%.1f,%.1f",
                    role, lastPhase, maxDrops, drops, maxRain, rain, events, local->GetEntity()->GetWorldPos().x, local->GetEntity()->GetWorldPos().y,
                    local->GetEntity()->GetWorldPos().z);
            if (lastPhase == 1) nearEvents = events;
            if (lastPhase >= 1 && lastPhase <= 2) phaseDrops[lastPhase] = drops;
            if (IPlayerInput* input = local->GetPlayerInput())
                input->OnAction(forward ? g_pGame->Actions().moveforward : g_pGame->Actions().moveback, eAAM_OnRelease, 0.0f);
            lastPhase = phase;
            eventsAt = CCoopRules::s_receivedFlowEvents;
            maxDrops = maxRain = -9.0f;
            nextStep = now;
            if (phase == 3)
            {
                // One player stands by the falls while the other is away, then they swap:
                // a client's spray follows its own player, not the first one.
                SprayCheck(fabs_tpl(phaseDrops[1] - phaseDrops[2]) > 0.02f, "ClientSprayFollowsOwnPlayer", role);
                SprayCheck(nearEvents >= 0 && nearEvents < 20, "ClientNoFlowStream", role);
            }
            return;
        }
        maxDrops = max(maxDrops, drops);
        maxRain = max(maxRain, rain);
        // Walk to and fro: every step moves the player, as a player near the falls does.
        if (phase >= 1 && phase <= 2 && now >= nextStep)
            if (IPlayerInput* input = local->GetPlayerInput())
            {
                input->OnAction(forward ? g_pGame->Actions().moveforward : g_pGame->Actions().moveback, eAAM_OnRelease, 0.0f);
                forward = !forward;
                input->OnAction(forward ? g_pGame->Actions().moveforward : g_pGame->Actions().moveback, eAAM_OnPress, 1.0f);
                nextStep = now + 0.6f;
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
    static int step = 0;
    static float stepAt = -1.0f;
    if (step == 0)
    {
        if (players.size() < 2) { stepAt = -1.0f; return; }
        if (stepAt < 0.0f) stepAt = now;
        if (now - stepAt < 8.0f) return;
        // Onslaught starts the team in the tank.
        for (CPlayer* player : players)
        {
            if (CNanoSuit* suit = player->GetNanoSuit()) suit->SetInvulnerability(true);
            if (IVehicle* vehicle = player->GetLinkedVehicle())
                if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(player->GetEntityId()))
                    seat->Exit(false, true);
        }
        stepAt = now;
        step = 5;
    }
    else if (step == 5 && now - stepAt >= 3.0f)
    {
        if (players.size() < 2) return;
        std::sort(players.begin(), players.end(), [](CPlayer* a, CPlayer* b) { return a->GetChannelId() < b->GetChannelId(); });
        PlaceSprayTeam(rules, { players[0] }, SprayNear);
        PlaceSprayTeam(rules, { players[1] }, SprayFar);
        storage->SetGlobalValue(SprayPhaseKey, 1);
        CryLogAlways("[CrysisCoop] SPRAYPROBE server phase=1 near=%u far=%u", players[0]->GetChannelId(), players[1]->GetChannelId());
        stepAt = now;
        step = 1;
    }
    else if (step == 1 && now - stepAt >= 8.0f)
    {
        if (players.size() < 2) return;
        std::sort(players.begin(), players.end(), [](CPlayer* a, CPlayer* b) { return a->GetChannelId() < b->GetChannelId(); });
        PlaceSprayTeam(rules, { players[0] }, SprayFar);
        PlaceSprayTeam(rules, { players[1] }, SprayNear);
        storage->SetGlobalValue(SprayPhaseKey, 2);
        CryLogAlways("[CrysisCoop] SPRAYPROBE server phase=2 near=%u far=%u", players[1]->GetChannelId(), players[0]->GetChannelId());
        stepAt = now;
        step = 2;
    }
    else if (step == 2 && now - stepAt >= 8.0f)
    {
        storage->SetGlobalValue(SprayPhaseKey, 3);
        CryLogAlways("[CrysisCoop] SPRAYPROBE server phase=3");
        stepAt = now;
        step = 3;
    }
    else if (step == 3 && now - stepAt >= 3.0f)
    {
        CryLogAlways("[CrysisCoop] SPRAYPROBE server done");
        step = 4;
    }
}
}
