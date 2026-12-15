#include "StdAfx.h"
#include "NetworkProbe.h"
#include "CoopGame.h"
#include "Player.h"
#include "IPlayerInput.h"
#include "GameActions.h"
#include "GameRules.h"
#include <IItemSystem.h>
#include <IWeapon.h>

namespace
{
// The shipped 'ssk' compression policy supports keys 0..32768.
constexpr TSynchedKey FixtureKey = 32001;
}

void CNetworkProbe::Init()
{
    if (const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_netprobe"))
    {
        const int role = arg->GetIValue();
        if (role >= 0 && role <= 2)
        {
            m_role = role;
            m_started = std::chrono::steady_clock::now();
            CryLogAlways("[CrysisCoop] NETPROBE begin role=%d", m_role);
        }
    }
}

void CNetworkProbe::Update(CCoopGame& game)
{
    if (m_role < 0)
        return;

    const float now = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count();
    IGameFramework* framework = game.GetIGameFramework();
    IActor* local = framework->GetClientActor();
    int players = 0;
    int alive = 0;
    IActor* pair[2] = {};
    if (!m_listening && game.GetGameRules())
    {
        game.GetGameRules()->AddHitListener(this);
        if (m_role == 0)
            game.GetGameRules()->GetEntity()->GetScriptTable()->SetValue("START_TIMER", 1);
        m_listening = true;
    }
    IEntityScriptProxy* rulesScript = game.GetGameRules() ? static_cast<IEntityScriptProxy*>(
        game.GetGameRules()->GetEntity()->GetProxy(ENTITY_PROXY_SCRIPT)) : nullptr;
    const bool inMatch = rulesScript && rulesScript->IsInState("InGame");
    const bool sample = now >= m_nextSample;
    if (sample)
    {
        m_nextSample = now + 1.0f;
        CryLogAlways("[CrysisCoop] NET sample role=%d t=%.1f server=%d multiplayer=%d started=%d level=%s local=%u match=%d",
            m_role, now, gEnv->bServer ? 1 : 0, gEnv->bMultiplayer ? 1 : 0,
            framework->IsGameStarted() ? 1 : 0, framework->GetLevelName() ? framework->GetLevelName() : "none", local ? local->GetEntityId() : 0, inMatch ? 1 : 0);
    }
    IActorIteratorPtr it = framework->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = it->Next())
    {
        if (!actor->IsPlayer())
            continue;
        ++players;
        if (actor->GetHealth() > 0 && !static_cast<CPlayer*>(actor)->GetSpectatorMode())
        {
            if (alive < 2)
                pair[alive] = actor;
            ++alive;
        }
        if (sample)
        {
            const Vec3 p = actor->GetEntity()->GetWorldPos();
            IItem* item = actor->GetCurrentItem();
            IWeapon* weapon = item ? item->GetIWeapon() : nullptr;
            IFireMode* fire = weapon ? weapon->GetFireMode(weapon->GetCurrentFireMode()) : nullptr;
            CryLogAlways("[CrysisCoop] NET actor role=%d t=%.1f id=%u channel=%u local=%d name=%s x=%.3f y=%.3f z=%.3f health=%d spectator=%u item=%s ammo=%d firing=%d",
                m_role, now, actor->GetEntityId(), actor->GetChannelId(), actor == local ? 1 : 0,
                actor->GetEntity()->GetName(), p.x, p.y, p.z, actor->GetHealth(),
                static_cast<CPlayer*>(actor)->GetSpectatorMode(), item ? item->GetEntity()->GetClass()->GetName() : "none",
                fire ? fire->GetAmmoCount() : -1, fire && fire->IsFiring() ? 1 : 0);
        }
    }
    if (sample)
        CryLogAlways("[CrysisCoop] NET players role=%d count=%d", m_role, players);

    // Test fixture: after both clients finish moving, put them on the same
    // confirmed walkable spawn platform. Revive resets the baseline to 100;
    // all subsequent health loss comes from ordinary weapon hits.
    if (m_role == 0 && gEnv->bServer && inMatch && alive == 2)
    {
        if (!m_pairReady)
            m_pairReady = now;
        if (!m_placed && now - m_pairReady >= 20)
        {
            if (pair[0]->GetChannelId() > pair[1]->GetChannelId())
                std::swap(pair[0], pair[1]);
            // Fixed flat platform from the successful 0.2.0.0 fixture. Random
            // spawn/movement positions can leave cover between the actors.
            const Vec3 anchor(1192.75f, 1306.68f, 136.05f);
            game.GetGameRules()->RevivePlayer(static_cast<CActor*>(pair[0]), anchor, Ang3(ZERO), 0, false);
            game.GetGameRules()->RevivePlayer(static_cast<CActor*>(pair[1]), anchor + Vec3(0, 3, 0), Ang3(ZERO), 0, false);
            CryLogAlways("[CrysisCoop] NET fixture placed shooter=%u target=%u", pair[0]->GetChannelId(), pair[1]->GetChannelId());
            game.GetServerSynchedStorage()->SetGlobalValue(FixtureKey, 1);
            m_placed = true;
        }
    }
    if (m_role > 0 && !m_placed && game.GetSynchedStorage())
    {
        int fixture = 0;
        if (game.GetSynchedStorage()->GetGlobalValue(FixtureKey, fixture) && fixture == 1)
        {
            m_placed = true;
            CryLogAlways("[CrysisCoop] NET fixture observed role=%d", m_role);
        }
    }

    if (local && framework->IsGameStarted() && m_role > 0)
    {
        CPlayer* player = static_cast<CPlayer*>(local);
        if (player->GetSpectatorMode() && sample && !m_spawned)
            gEnv->pConsole->ExecuteString("join_game");
        if (!player->GetSpectatorMode() && player->GetHealth() > 0)
        {
            if (!m_spawned)
            {
                m_spawned = true;
                CryLogAlways("[CrysisCoop] NET spawned role=%d id=%u", m_role, local->GetEntityId());
            }
            if (!m_joined && inMatch && alive == 2)
                m_joined = now;
            IPlayerInput* input = m_joined ? player->GetPlayerInput() : nullptr;
            const float elapsed = now - m_joined;
            // Feed analog input each frame, including zero after the movement
            // interval, so focus changes cannot leave a pressed key behind.
            if (input)
                input->OnAction(game.Actions().xi_movey, eAAM_OnHold, elapsed >= 5 && elapsed < 7 ? 1.0f : 0.0f);
            if (input && m_stage == 0 && elapsed >= 5)
            {
                CryLogAlways("[CrysisCoop] NET action role=%d move=begin", m_role);
                m_stage = 1;
            }
            if (input && m_stage == 1 && elapsed >= 7)
            {
                // Random spawn orientations can put the muzzle against cover.
                // Aim into open sky before the pre-fixture weapon sample.
                player->SetViewRotation(Quat::CreateRotationVDir(Vec3(0, 1, 1).GetNormalizedSafe()));
                input->OnAction(game.Actions().attack1, eAAM_OnPress, 1);
                CryLogAlways("[CrysisCoop] NET action role=%d move=end fire=begin", m_role);
                m_stage = 2;
            }
            if (input && m_stage == 2 && elapsed < 10)
            {
                player->SetViewRotation(Quat::CreateRotationVDir(Vec3(0, 1, 1).GetNormalizedSafe()));
                if (sample)
                    input->OnAction(game.Actions().attack1, eAAM_OnPress, 1);
            }
            if (input && m_stage == 2 && elapsed >= 10)
            {
                input->OnAction(game.Actions().attack1, eAAM_OnRelease, 0);
                CryLogAlways("[CrysisCoop] NET action role=%d fire=end", m_role);
                m_stage = 3;
            }
            // Switch through the item system directly, like the native freefall,
            // revive and ladder paths that never mark the network aspect.
            IItemSystem* items = framework->GetIItemSystem();
            if (input && m_role == 2 && m_stage >= 3 && m_switchStage == 0 && elapsed >= 11)
            {
                IEntityClass* fists = gEnv->pEntitySystem->GetClassRegistry()->FindClass("Fists");
                const EntityId fistsId = fists && player->GetInventory() ? player->GetInventory()->GetItemByClass(fists) : 0;
                m_switchBack = player->GetInventory() ? player->GetInventory()->GetCurrentItem() : 0;
                if (fistsId && m_switchBack && fistsId != m_switchBack)
                    items->SetActorItem(player, fistsId);
                CryLogAlways("[CrysisCoop] NET switch role=2 item=Fists from=%u", m_switchBack);
                m_switchStage = 1;
            }
            if (input && m_role == 2 && m_switchStage == 1 && elapsed >= 14)
            {
                if (m_switchBack)
                    items->SetActorItem(player, m_switchBack);
                CryLogAlways("[CrysisCoop] NET switch role=2 item=back to=%u", m_switchBack);
                m_switchStage = 2;
            }
            IActor* target = alive == 2 ? (pair[0] == local ? pair[1] : pair[0]) : nullptr;
            if (input && m_placed && m_stage >= 3 && target && elapsed >= 15 &&
                (target->GetEntity()->GetWorldPos() - player->GetEntity()->GetWorldPos()).GetLength() < 5)
            {
                if (!m_aimStarted)
                {
                    m_aimStarted = now;
                    if (m_role == 2)
                        input->OnAction(game.Actions().speedmode, eAAM_OnPress, 1);
                    CryLogAlways("[CrysisCoop] NET aim role=%d targetChannel=%u", m_role, target->GetChannelId());
                }
                if (m_role == 1)
                {
                    const Vec3 eye = player->GetEntity()->GetWorldPos() + player->GetLocalEyePos();
                    const Vec3 chest = target->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.2f);
                    player->SetViewRotation(Quat::CreateRotationVDir((chest - eye).GetNormalizedSafe()));
                    if (m_stage == 3 && now - m_aimStarted >= 3)
                    {
                        input->OnAction(game.Actions().attack1, eAAM_OnPress, 1);
                        CryLogAlways("[CrysisCoop] NET aimedFire begin role=1 targetChannel=%u", target->GetChannelId());
                        m_stage = 4;
                    }
                }
            }
            if (input && m_stage == 4 && (now - m_aimStarted >= 12 || !target))
            {
                input->OnAction(game.Actions().attack1, eAAM_OnRelease, 0);
                CryLogAlways("[CrysisCoop] NET aimedFire end role=1");
                m_stage = 5;
            }
        }
    }
    // A hard limit for this opt-in test only. The harness still checks evidence.
    if (now >= (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_netlongprobe") ? 150 : 90))
    {
        CryLogAlways("[CrysisCoop] NETPROBE quit role=%d", m_role);
        gEnv->pSystem->Quit();
    }
}

void CNetworkProbe::OnHit(const HitInfo& hit)
{
    CryLogAlways("[CrysisCoop] NET hit role=%d shooter=%u target=%u damage=%.2f remote=%d bullet=%d",
        m_role, hit.shooterId, hit.targetId, hit.damage, hit.remote ? 1 : 0, hit.bulletType);
}

void CNetworkProbe::Shutdown(CCoopGame& game)
{
    if (m_listening && game.GetGameRules())
        game.GetGameRules()->RemoveHitListener(this);
    m_listening = false;
}
