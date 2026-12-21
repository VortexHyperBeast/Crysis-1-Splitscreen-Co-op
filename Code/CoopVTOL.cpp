#include "StdAfx.h"
#include "CoopVTOL.h"
#include "CoopRules.h"
#include "Game.h"
#include "GameActions.h"
#include "Actor.h"
#include <IVehicleSystem.h>
#include <IActionMapManager.h>
#include <map>

namespace
{
constexpr TSynchedKey SphereRadiusKey = 32038;
// The source's v_altitudeLimit for this chapter: above it the engine gives no lift.
constexpr float AltitudeLimit = 380.0f;
const char* const Names[] = { "Player_VTOL", "CoopVTOL2", "CoopVTOL3", "CoopVTOL4" };
IEntity* Named(const char* name) { return gEnv->pEntitySystem->FindEntityByName(name); }
IVehicle* Aircraft(unsigned index)
{
    IEntity* entity = Named(Names[index]);
    return entity ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(entity->GetId()) : nullptr;
}
void Stop(IEntity* entity)
{
    if (IPhysicalEntity* physics = entity->GetPhysics())
    {
        pe_action_set_velocity velocity;
        velocity.v = velocity.w = Vec3(ZERO);
        physics->Action(&velocity);
    }
}
}

void PlaceCoopVTOL(CCoopRules& rules, IVehicle& vehicle, const Vec3& position, const Quat& rotation)
{
    vehicle.GetEntity()->SetWorldTM(Matrix34(Matrix33(rotation), position));
    Stop(vehicle.GetEntity());
    // The pilot owns the flight physics. A server-only teleport is immediately
    // replaced by that client's old position, including when reusing its VTOL.
    string guid, transform;
    guid.Format("%llx", vehicle.GetEntity()->GetGuid());
    transform.Format("%f,%f,%f,%f,%f,%f,%f", position.x, position.y, position.z, rotation.w, rotation.v.x, rotation.v.y, rotation.v.z);
    rules.SendFlowEvent(CCoopRules::eFlow_VTOLPlace, guid, transform);
}

bool CCoopVTOL::IsAircraft(EntityId id)
{
    IEntity* entity = gEnv->pEntitySystem->GetEntity(id);
    if (entity)
        for (const char* name : Names)
            if (!strcmp(entity->GetName(), name)) return true;
    return false;
}

void CCoopVTOL::Update(CCoopRules& rules)
{
    auto* framework = g_pGame->GetIGameFramework();
    auto* storage = gEnv->bServer ? g_pGame->GetServerSynchedStorage() : g_pGame->GetSynchedStorage();
    const float now = gEnv->pTimer->GetCurrTime();
    if (gEnv->bClient)
    {
        // This is the source's vehicle_no_seat_change_and_exit filter: all
        // players stay pilots throughout this airborne mission.
        CActor* actor = static_cast<CActor*>(framework->GetClientActor());
        if (IActionFilter* filter = g_pGame->Actions().FilterVehicleNoSeatChangeAndExit())
            filter->Enable(actor && actor->GetLinkedVehicle());
        if (ICVar* limit = gEnv->pConsole->GetCVar("v_altitudeLimit"))
        {
            if (!m_clientConfigured) m_oldAltitude = limit->GetFVal();
            limit->Set(AltitudeLimit);
        }
        m_clientConfigured = true;
        float radius = 0;
        if (storage) storage->GetGlobalValue(SphereRadiusKey, radius);
        IEntity* sphere = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(0x473EDC07C1AA4959ULL));
        IVehicle* vehicle = actor ? actor->GetLinkedVehicle() : nullptr;
        float frost = 0;
        if (vehicle && sphere && radius > 0)
        {
            frost = clamp_tpl((radius - 15 - vehicle->GetEntity()->GetWorldPos().GetDistance(sphere->GetWorldPos())) * 0.0075f + 1, 0.0f, 1.0f);
            if (vehicle->GetEntity()->GetWorldPos().GetDistance(sphere->GetWorldPos()) < radius)
                if (IVehicleMovement* movement = vehicle->GetMovement())
                {
                    movement->StopEngine();
                    movement->DisableEngine(true);
                    movement->EnableMovementProcessing(false);
                }
        }
        // BasicEntity transform replication does not carry this authored scale.
        // All clients use the radius from the server's expansion graph.
        if (sphere && radius > 15) sphere->SetScale(Vec3((radius - 15) / 1600));
        gEnv->p3DEngine->SetPostEffectParam("ScreenFrost_Amount", frost);
        gEnv->p3DEngine->SetPostEffectParam("ScreenFrost_CenterAmount", frost);
        gEnv->p3DEngine->SetPostEffectParam("Global_User_Brightness", max(1.0f, frost / 0.6f));
        gEnv->p3DEngine->SetPostEffectParam("Global_User_Saturation", 1 - frost);
    }
    if (!gEnv->bServer || !m_active || !rules.TeamEquipmentReady()) return;
    if (storage) storage->SetGlobalValue(SphereRadiusKey, m_radius);
    std::map<int, CActor*> players;
    IActorIteratorPtr it = framework->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = it->Next())
        // A player waiting as a spectator (the level's start hold) gets no aircraft yet.
        if (actor->IsPlayer() && framework->GetNetChannel(actor->GetChannelId()) &&
            !static_cast<CActor*>(actor)->GetSpectatorMode())
            players[actor->GetChannelId()] = static_cast<CActor*>(actor);
    // Vacated slots can be reused; a reconnect with the same name keeps its slot.
    for (auto& pilot : m_pilots)
    {
        // Revive/reset can temporarily replace an actor or clear its link.
        // Only a departed network channel relinquishes the aircraft.
        const bool present = pilot.channel && framework->GetNetChannel(pilot.channel);
        if (present) pilot.disconnectedAt = 0;
        if (!present && pilot.actor)
        {
            if (!pilot.disconnectedAt) pilot.disconnectedAt = now;
            if (now - pilot.disconnectedAt < 3) continue;
            const unsigned slot = unsigned(&pilot - m_pilots);
            if (IVehicle* vehicle = Aircraft(slot)) vehicle->GetEntity()->Hide(true);
            m_pending.erase(pilot.actor);
            pilot.actor = 0;
        }
    }
    for (const auto& entry : players)
    {
        CActor* actor = entry.second;
        unsigned slot = 4;
        for (unsigned i = 0; i < 4; ++i)
            if (m_pilots[i].actor == actor->GetEntityId() || m_pilots[i].channel == entry.first)
            {
                slot = i;
                if (m_pilots[i].actor != actor->GetEntityId())
                {
                    m_pending.erase(m_pilots[i].actor);
                    m_pilots[i].actor = actor->GetEntityId();
                    m_pending.insert(actor->GetEntityId());
                }
                break;
            }
        if (slot == 4)
        {
            for (unsigned i = 0; i < 4; ++i)
                if (!m_pilots[i].actor && m_pilots[i].name == actor->GetEntity()->GetName()) { slot = i; break; }
            if (slot == 4)
                for (unsigned i = 0; i < 4; ++i) if (!m_pilots[i].actor) { slot = i; break; }
            if (slot == 4) continue;
            m_pilots[slot].actor = actor->GetEntityId();
            m_pilots[slot].channel = entry.first;
            m_pilots[slot].name = actor->GetEntity()->GetName();
            m_pending.insert(actor->GetEntityId());
        }
        Pilot& pilot = m_pilots[slot];
        pilot.name = actor->GetEntity()->GetName();
        pilot.channel = entry.first;
        IVehicle* vehicle = Aircraft(slot);
        if (!vehicle || actor->GetHealth() <= 0) { pilot.prepared = false; continue; }
        // Vehicle reset may deliver a delayed seat exit. Pilots cannot leave
        // their aircraft in this chapter, so restore that emptied pilot seat.
        if (pilot.used && !m_pending.count(actor->GetEntityId()) && !vehicle->IsDestroyed())
        {
            vehicle->GetEntity()->Hide(false);
            if (!actor->GetLinkedVehicle())
                if (IVehicleSeat* seat = vehicle->GetSeatById(1))
                {
                    const EntityId passenger = seat->GetPassenger();
                    if (!passenger || passenger == actor->GetEntityId())
                    {
                        if (passenger) seat->Exit(false, true);
                        seat->Enter(actor->GetEntityId(), false);
                    }
                }
        }
        // HitPassenger can leave a friendly-fire protected survivor on foot.
        // This airborne chapter gives that survivor a replacement too.
        if (vehicle->IsDestroyed() && !actor->GetLinkedVehicle())
        {
            if (!pilot.destroyedAt) pilot.destroyedAt = now;
            if (now - pilot.destroyedAt > 5) m_pending.insert(actor->GetEntityId());
        }
        if (m_pending.count(actor->GetEntityId()))
        {
            if (!pilot.prepared)
            {
                // Reset an empty aircraft on every peer before reusing destroyed
                // parts/seats. Normal damage replication alone cannot revive it.
                if (vehicle->IsDestroyed() || pilot.used)
                {
                    rules.SendFlowEvent(CCoopRules::eFlow_VTOLReset, Names[slot]);
                    vehicle->Reset(true);
                    if (IVehicleMovement* movement = vehicle->GetMovement())
                    {
                        movement->EnableMovementProcessing(true);
                        movement->DisableEngine(false);
                        // A cold engine needs seconds of ignition, and the aircraft
                        // drops into the trees meanwhile. Respawn it already running.
                        movement->OnEvent(IVehicleMovement::eVME_WarmUpEngine, SVehicleMovementEventParams());
                    }
                }
                IEntity* anchor = Named("TagPoint3");
                bool following = false;
                Vec3 position = anchor ? anchor->GetWorldPos() : Vec3(622, 339, 354);
                Quat rotation = anchor ? anchor->GetWorldRotation() : Quat(IDENTITY);
                if (pilot.used) rules.VTOLCheckpoint(position, rotation);
                for (unsigned i = 0; i < 4; ++i)
                {
                    if (pilot.used || i == slot || !m_pilots[i].actor) continue;
                    IActor* other = framework->GetIActorSystem()->GetActor(m_pilots[i].actor);
                    IVehicle* lead = other && other->GetHealth() > 0 ? other->GetLinkedVehicle() : nullptr;
                    if (!lead || lead->IsDestroyed()) continue;
                    position = lead->GetEntity()->GetWorldPos();
                    rotation = lead->GetEntity()->GetWorldRotation();
                    following = true;
                    break;
                }
                // The opening valley is narrow: a lateral formation puts the
                // second aircraft against its cliff. Trail along the valley.
                const float offset = following ? float(slot + 1) * 55 : float(slot) * 55;
                position -= rotation.GetColumn1() * offset;
                position.z += following ? float(slot + 1) * 12 : float(slot) * 12;
                // The sphere keeps growing while the team is down: a restart inside it freezes the new
                // aircraft at once and wipes the team again, over and over. Start outside it, facing away.
                if (IEntity* sphere = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(0x473EDC07C1AA4959ULL)))
                    if (m_radius > 0)
                    {
                        const Vec3 center = sphere->GetWorldPos();
                        const float margin = m_radius + 250.0f + float(slot) * 55;
                        Vec3 away = position - center;
                        away.z = 0;
                        if (away.GetLengthSquared() < 1) away = -rotation.GetColumn1();
                        if (position.GetDistance(center) < margin)
                        {
                            away.NormalizeSafe();
                            position.x = center.x + away.x * margin;
                            position.y = center.y + away.y * margin;
                            rotation = Quat::CreateRotationVDir(away);
                            CryLogAlways("[CrysisCoop] ASCENSION restart moved out of the sphere radius=%.1f slot=%d", m_radius, int(slot));
                        }
                    }
                for (int x = -1; x <= 1; ++x)
                    for (int y = -1; y <= 1; ++y)
                        position.z = max(position.z, gEnv->p3DEngine->GetTerrainElevation(position.x + x * 12, position.y + y * 12) + 30);
                // Four aircraft placed at once stack up past the ceiling; the last one fell.
                position.z = min(position.z, AltitudeLimit - 15);
                PlaceCoopVTOL(rules, *vehicle, position, rotation);
                vehicle->GetEntity()->Hide(false);
                vehicle->SetOwnerId(actor->GetEntityId());
                pilot.readyAt = now + 0.75f;
                pilot.prepared = true;
                pilot.frozenAt = 0;
                pilot.destroyedAt = 0;
            }
            if (now < pilot.readyAt) continue;
            IVehicleSeat* seat = vehicle->GetSeatById(1);
            if (!seat || (seat->GetPassenger() != actor->GetEntityId() && !seat->Enter(actor->GetEntityId(), false))) continue;
            if (IVehicleMovement* movement = vehicle->GetMovement()) movement->StartEngine(actor->GetEntityId());
            CryLogAlways("[CrysisCoop] ASCENSION pilot channel=%u vehicle=%s seat=1 damage=%.2f", actor->GetChannelId(), Names[slot], vehicle->GetDamageRatio());
            m_pending.erase(actor->GetEntityId());
            pilot.prepared = false;
            pilot.used = true;
        }
        // The original expanding sphere disables a caught aircraft and destroys
        // it five seconds later. Each aircraft is checked independently.
        IEntity* sphere = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(0x473EDC07C1AA4959ULL));
        if (!vehicle->IsDestroyed() && sphere && m_radius > 0 &&
            vehicle->GetEntity()->GetWorldPos().GetDistance(sphere->GetWorldPos()) < m_radius)
        {
            if (!pilot.frozenAt) pilot.frozenAt = now;
            if (IVehicleMovement* movement = vehicle->GetMovement())
            {
                movement->StopEngine(); movement->DisableEngine(true); movement->EnableMovementProcessing(false);
            }
            if (now - pilot.frozenAt > 5)
                vehicle->OnHit(vehicle->GetEntityId(), 0, 10000, vehicle->GetEntity()->GetWorldPos(), 0, "normal", false);
        }
    }
}

void CCoopVTOL::Shutdown()
{
    if (!m_clientConfigured) return;
    if (IActionFilter* filter = g_pGame->Actions().FilterVehicleNoSeatChangeAndExit()) filter->Enable(false);
    if (ICVar* limit = gEnv->pConsole->GetCVar("v_altitudeLimit")) limit->Set(m_oldAltitude);
    gEnv->p3DEngine->SetPostEffectParam("ScreenFrost_Amount", 0);
    gEnv->p3DEngine->SetPostEffectParam("ScreenFrost_CenterAmount", 0);
    gEnv->p3DEngine->SetPostEffectParam("Global_User_Brightness", 1);
    gEnv->p3DEngine->SetPostEffectParam("Global_User_Saturation", 1);
    m_clientConfigured = false;
}
