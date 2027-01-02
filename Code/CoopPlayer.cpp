#include "StdAfx.h"
#include "CoopMode.h"
#include "CoopPlayer.h"
#include "CoopGame.h"
#include "CoopRevive.h"
#include "CoopCombat.h"
#include "CoopSleep.h"
#include "Item.h"
#include "OffHand.h"
#include <IAgent.h>
#include <IAISystem.h>
#include <I3DEngine.h>
#include <IMaterial.h>
#include <ISurfaceType.h>
#include <IVehicleSystem.h>
#include "CoopRules.h"
#include "SplitScreen.h"
#include "SplitTurret.h"

namespace
{
bool VehicleWeaponSeat(CActor& actor)
{
    IVehicle* vehicle = actor.GetLinkedVehicle();
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(actor.GetEntityId()) : nullptr;
    return seat && (seat->IsDriver() || seat->IsGunner() || SplitTurret::RoleOf(actor.GetEntityId()) == SplitTurret::Role_Aims);
}

bool PersonalItem(CActor& actor, EntityId item)
{
    IVehicle* vehicle = actor.GetLinkedVehicle();
    if (!item || !vehicle) return false;
    for (int index = 0; index < vehicle->GetWeaponCount(); ++index)
        if (vehicle->GetWeaponId(index) == item) return false;
    return true;
}

void HolsterVehicleItems(CActor& actor, IInventory& inventory, EntityId& saved)
{
    if (!VehicleWeaponSeat(actor)) return;
    IItemSystem* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    const EntityId current = inventory.GetCurrentItem();
    if (PersonalItem(actor, current) && inventory.FindItem(current) >= 0) saved = current;
    if (inventory.FindItem(saved) < 0 && inventory.FindItem(inventory.GetHolsteredItem()) >= 0) saved = inventory.GetHolsteredItem();
    if (PersonalItem(actor, inventory.GetCurrentItem()))
    {
        actor.HolsterItem(true);
        // HolsterItem does nothing if the seat already saved a holstered item.
        // A later selection RMI can nevertheless have drawn that rifle again.
        if (PersonalItem(actor, inventory.GetCurrentItem())) items->SetActorItem(&actor, EntityId(0), false);
    }
    for (int index = 0; index < inventory.GetCount(); ++index)
        if (IItem* item = items->GetItem(inventory.GetItem(index)))
            if (static_cast<CItem*>(item)->IsSelected() && PersonalItem(actor, item->GetEntityId())) item->Select(false);
}
}

void CCoopPlayer::SetIntroFlightView(float pitch)
{
    m_linkStats.viewQuatLinked = Quat::CreateRotationX(DEG2RAD(pitch));
    m_linkStats.baseQuatLinked = IDENTITY;
    if (IEntity* anchor = GetLinkedEntity())
        SetViewRotation(anchor->GetWorldRotation() * m_linkStats.viewQuatLinked);
}

void CCoopPlayer::SetIntroFlightLook(const Vec3& direction)
{
    IEntity* anchor = GetLinkedEntity();
    if (!anchor) return;
    const Quat view = Quat::CreateRotationVDir(direction.GetNormalized());
    m_linkStats.viewQuatLinked = !anchor->GetWorldRotation() * view;
    m_linkStats.baseQuatLinked = IDENTITY;
    SetViewRotation(view);
}

void CCoopPlayer::SetIntroFreefall(int8 state)
{
    m_introFreefall = state;
    ChangeParachuteState(state);
    if (state != 1 && state != 3 && GetNanoSuit()) GetNanoSuit()->PlaySound(ESound_FreeFall, 1, true);
}

void CCoopPlayer::UpdateStats(float frameTime)
{
    // The base call clears the state of a linked player every frame: the arms
    // would never see it and each clear kicks the view.
    if (m_introFreefall) m_stats.inFreefall = 0;
    CPlayer::UpdateStats(frameTime);
    if (m_introFreefall) m_stats.inFreefall = m_introFreefall;
}

// The owning client is authoritative for its selected item (ASPECT_CURRENT_ITEM).
// Same wire format as CPlayer::NetSerialize; only this aspect is handled here.
bool CCoopPlayer::NetSerialize(TSerialize ser, EEntityAspects aspect, uint8 profile, int flags)
{
    if (aspect != ASPECT_CURRENT_ITEM)
        return CPlayer::NetSerialize(ser, aspect, profile, flags);

    const bool reading = ser.IsReading();
    EntityId item = reading ? 0 : NetGetCurrentItem();
    bool hasWeapon = item != 0;
    ser.Value("hasWeapon", hasWeapon, 'bool');
    ser.Value("currentItemId", item, 'eid');
    if (!reading)
        return true;
    // The item is not bound on this machine yet; the network retries the read.
    if (hasWeapon && !item)
    {
        ser.FlagPartialRead();
        return true;
    }
    // The stock read selected once and silently kept the old item whenever the
    // selection was not possible yet (e.g. a picked up weapon whose ClPickUp had
    // not arrived) and ignored "nothing selected". Remember the owner's choice
    // and keep applying it until it holds.
    if (item != m_netItem || !m_netItemPending)
    {
        m_netItem = item;
        m_netItemPending = true;
        m_netItemLogged = false;
        m_netItemAge = 0;
    }
    ApplyNetItem();
    return true;
}

// Items the server gave a player here while an old one of the same kind was still in the inventory.
namespace
{
struct NotTakenItem { EntityId actor, item; float age; };
std::vector<NotTakenItem> g_notTaken;
}
namespace CoopItems
{
void NotTaken(EntityId actor, EntityId item)
{
    for (const NotTakenItem& known : g_notTaken) if (known.actor == actor && known.item == item) return;
    g_notTaken.push_back({ actor, item, 0 });
}
}

void CCoopPlayer::UpdateNotTaken(IInventory& inventory, float frameTime)
{
    for (size_t i = 0; i < g_notTaken.size(); )
    {
        NotTakenItem& wanted = g_notTaken[i];
        IItem* item = nullptr;
        if (wanted.actor == GetEntityId())
        {
            wanted.age += frameTime;
            item = GetItem(wanted.item);
            // Gone, taken by now, or somebody else's: nothing to do.
            const bool over = !item || static_cast<CItem*>(item)->GetOwnerId() != GetEntityId() || inventory.FindItem(wanted.item) >= 0 || wanted.age > 10.0f;
            const EntityId same = over ? 0 : inventory.GetItemByClass(item->GetEntity()->GetClass());
            // An item the server refused is removed there and goes here at once. One that is still here after
            // this time is the one the server counts, and the old one is a leftover.
            const bool leftover = !over && wanted.age > 2.5f;
            if (over || !same || leftover || !gEnv->pEntitySystem->GetEntity(same))
            {
                if (!over)
                {
                    const bool held = same && inventory.GetCurrentItem() == same;
                    if (held)
                        if (CItem* old = GetItem(same)) old->Select(false);
                    if (same) inventory.RemoveItem(same);
                    inventory.AddItem(wanted.item);
                    if (held)
                    {
                        inventory.SetCurrentItem(0);
                        SelectItem(wanted.item, false);
                    }
                    CryLogAlways("[SplitScreen] items: %s takes %s after all, %.2f s after it came", GetEntity()->GetName(), item->GetEntity()->GetClass()->GetName(), wanted.age);
                }
                g_notTaken.erase(g_notTaken.begin() + i);
                continue;
            }
        }
        // Left over from a player or a level that is gone.
        else if (!gEnv->pEntitySystem->GetEntity(wanted.actor)) { g_notTaken.erase(g_notTaken.begin() + i); continue; }
        ++i;
    }
}

// Something into empty hands: a gun, else bare fists, else whatever there is (binoculars).
void CCoopPlayer::TakeAnyItem()
{
    if (!GetCurrentItem()) SelectNextItem(1, false, "primary");
    if (!GetCurrentItem()) SelectNextItem(1, false, "secondary");
    if (!GetCurrentItem())
        if (CItem* fists = GetItemByClass(CItem::sFistsClass)) SelectItem(fists->GetEntityId(), false);
    if (!GetCurrentItem()) SelectNextItem(1, false, nullptr);
}

void CCoopPlayer::ApplyNetItem()
{
    IInventory* inventory = GetInventory();
    if (!inventory)
        return;
    // A selection sent before entering can arrive after the vehicle's Enter
    // RMI. It must not put a rifle back in the driver's or gunner's hands.
    if (VehicleWeaponSeat(*this))
    {
        HolsterVehicleItems(*this, *inventory, m_vehicleItem);
        m_netItemPending = false;
        return;
    }
    if (inventory->GetCurrentItem() != m_netItem)
    {
        if (!m_netItem)
        {
            HolsterItem(true);
            // HolsterItem does nothing while another item is still remembered as put away.
            if (PersonalItem(*this, inventory->GetCurrentItem())) g_pGame->GetIGameFramework()->GetIItemSystem()->SetActorItem(this, EntityId(0), false);
        }
        else if (inventory->FindItem(m_netItem) >= 0)
            SelectItem(m_netItem, false);
    }
    const EntityId current = inventory->GetCurrentItem();
    if (current == m_netItem)
    {
        if (m_netItemLogged)
            CryLogAlways("[CrysisCoop] ITEM sync applied actor=%u channel=%u item=%u after=%.2f",
                GetEntityId(), GetChannelId(), m_netItem, m_netItemAge);
        m_netItemPending = false;
        return;
    }
    if (!m_netItemLogged)
    {
        IEntity* wanted = gEnv->pEntitySystem->GetEntity(m_netItem);
        CryLogAlways("[CrysisCoop] ITEM sync pending actor=%u channel=%u item=%u class=%s inInventory=%d current=%u",
            GetEntityId(), GetChannelId(), m_netItem, wanted ? wanted->GetClass()->GetName() : "none",
            m_netItem && inventory->FindItem(m_netItem) >= 0 ? 1 : 0, current);
        m_netItemLogged = true;
    }
}

// The server takes away the pistol of the multiplayer start and has us select the pack's own by its class
// name. While both are here that picks the old one, and when it goes the inventory keeps pointing at an item
// that is gone: nothing in the hands, yet "something is selected" to every check (respawn with a SOCOM).
void CCoopPlayer::UpdateLostItem(IInventory& inventory, bool canSelect, float frameTime)
{
    if (CItem* item = static_cast<CItem*>(GetCurrentItem()))
    {
        m_handsClass = item->GetEntity()->GetClass();
        m_lostItemAge = 0;
        return;
    }
    if (inventory.GetCurrentItem())
    {
        inventory.SetCurrentItem(0);
        m_lostItemAge = 0.001f;
    }
    if (m_lostItemAge <= 0) return;
    if (!canSelect || GetLinkedVehicle() || CCoopRevive::Downed(GetEntityId()))
    {
        // Died, or something else has the hands: the usual paths give the weapon back.
        m_lostItemAge = 0;
        return;
    }
    if (g_pGame->GetIGameFramework()->GetIViewSystem()->IsPlayingCutScene()) return;
    m_lostItemAge += frameTime;
    // The same kind of weapon first; its replacement can arrive a moment later.
    if (const EntityId same = m_handsClass ? inventory.GetItemByClass(m_handsClass) : 0) SelectItem(same, false);
    if (m_lostItemAge > 1.0f) TakeAnyItem();
    if (GetCurrentItem() || m_lostItemAge > 5.0f)
    {
        CryLogAlways("[SplitScreen] item in the hands was removed: took %s after %.2f s",
            GetCurrentItem() ? GetCurrentItem()->GetEntity()->GetClass()->GetName() : "nothing", m_lostItemAge);
        m_lostItemAge = 0;
    }
}

// Nothing in the hands and nothing put away that could come back, although the player owns something: the level
// took the weapon that a scene had put away and handed out others (Awakening's capture, which gives the fists).
void CCoopPlayer::UpdateBareHands(IInventory& inventory, float frameTime)
{
    COffHand* offHand = static_cast<COffHand*>(GetItemByClass(CItem::sOffHandClass));
    const SPlayerStats* stats = static_cast<const SPlayerStats*>(GetActorStats());
    if (GetCurrentItem() || GetHolsteredItem() || inventory.GetCount() <= 0 || GetHealth() <= 0 || GetSpectatorMode() || GetLinkedVehicle() ||
        (offHand && offHand->GetOffHandState() != eOHS_INIT_STATE) || (stats && (stats->isOnLadder || stats->inFreefall.Value() > 0)) ||
        CCoopRevive::Downed(GetEntityId()) || g_pGame->GetIGameFramework()->GetIViewSystem()->IsPlayingCutScene())
    {
        m_bareAge = 0;
        return;
    }
    m_bareAge += frameTime;
    if (m_bareAge < 1.0f) return;
    m_bareAge = -4.0f;   // the next try, if this one fails
    // Forget what was put away and is gone; as long as it is remembered nothing else can be put away.
    if (inventory.GetHolsteredItem()) inventory.HolsterItem(false);
    if (!GetCurrentItem() && inventory.GetCurrentItem()) inventory.SetCurrentItem(0);
    TakeAnyItem();
    const string hands = GetCurrentItem() ? GetCurrentItem()->GetEntity()->GetClass()->GetName() : "nothing";
    if (hands != "nothing" || !m_bareLogged) CryLogAlways("[SplitScreen] bare hands: took %s of %d items", hands.c_str(), inventory.GetCount());
    m_bareLogged = hands == "nothing";
}

// The server's side of the same: the window says it holds something, and here the hands stay empty, because the
// item is not in this inventory. Take what is, and tell the window; it must not go on shooting with a leftover.
void CCoopPlayer::UpdateServerHands(IInventory& inventory, float frameTime)
{
    if (GetCurrentItem() || !m_netItem || !IsPlayer() || GetHealth() <= 0 || GetSpectatorMode() || GetLinkedVehicle() || CCoopRevive::Downed(GetEntityId()))
    {
        m_serverBareAge = 0;
        if (GetCurrentItem()) m_serverBareTries = 0;
        return;
    }
    m_serverBareAge += frameTime;
    if (m_serverBareAge < 4.0f || m_serverBareTries >= 5) return;
    m_serverBareAge = 0;
    ++m_serverBareTries;
    if (inventory.GetCurrentItem()) inventory.SetCurrentItem(0);
    const bool owned = inventory.FindItem(m_netItem) >= 0;
    if (owned) SelectItem(m_netItem, false);
    else if (inventory.GetCount() > 0)
    {
        TakeAnyItem();
        if (CItem* item = static_cast<CItem*>(GetCurrentItem()))
            GetGameObject()->InvokeRMI(CActor::ClSelectItemByName(), CActor::SelectItemParams(item->GetEntity()->GetClass()->GetName()), eRMI_ToRemoteClients);
    }
    else GetGameObject()->InvokeRMI(CActor::ClClearInventory(), CActor::NoParams(), eRMI_ToAllClients | eRMI_NoLocalCalls);
    CryLogAlways("[SplitScreen] server hands: channel=%u held an item %s here, took %s of %d items", GetChannelId(), owned ? "not selected" : "not owned",
        GetCurrentItem() ? GetCurrentItem()->GetEntity()->GetClass()->GetName() : "nothing", inventory.GetCount());
}

void CCoopPlayer::UpdateItemSync(float frameTime)
{
    if (!gEnv->bMultiplayer)
        return;
    IInventory* inventory = GetInventory();
    if (!inventory)
        return;
    if (!gEnv->bServer) UpdateNotTaken(*inventory, frameTime);
    const bool seated = VehicleWeaponSeat(*this);
    if (seated) HolsterVehicleItems(*this, *inventory, m_vehicleItem);
    else
    {
        // Driver seats have no mounted item's StopUse to restore the previous
        // weapon. Keep the owning client's selection through a seated start.
        if (m_wasVehicleWeaponSeat && IsClient() && GetHealth() > 0 && !inventory->GetCurrentItem() && inventory->FindItem(m_vehicleItem) >= 0)
            SelectItem(m_vehicleItem, false);
        if (inventory->FindItem(inventory->GetCurrentItem()) >= 0) m_vehicleItem = inventory->GetCurrentItem();
    }
    m_wasVehicleWeaponSeat = seated;
    if (IsClient())
    {
        // Several native paths (freefall, revive, ladders, pickups) call the
        // item system directly and never mark the aspect, leaving the other
        // machines on the previous item.
        // A dead player watching a cutscene sees it clearly, not through the death blur.
        if (GetHealth() <= 0 && g_pGame->GetIGameFramework()->GetIViewSystem()->IsPlayingCutScene())
        {
            m_sceneFxTimer -= frameTime;
            if (m_sceneFxTimer <= 0)
            {
                m_sceneFxTimer = 0.5f;
                ResetScreenFX();
                // The death view's blur is a plain post effect, outside the blend groups.
                gEnv->p3DEngine->SetPostEffectParam("FilterBlurring_Amount", 0.0f);
                gEnv->p3DEngine->SetPostEffectParam("FilterRadialBlurring_Amount", 0.0f);
            }
        }
        else m_sceneFxTimer = 0;
        // Split-screen: a window that joined with the others sometimes starts empty-handed
        // although its weapons arrived (Recovery, 3 players): take one up, only just after spawning.
        if (SplitScreen::Enabled())
        {
            const bool alive = GetHealth() > 0 && !GetSpectatorMode();
            if (!alive) m_spawnAge = 0;
            else m_spawnAge += frameTime;
            m_died = m_died || (m_lived && !alive);
            m_lived = m_lived || alive;
            // Or back after bleeding out: what the hands held as they went down stays put away
            // (Exodus: empty hands for minutes). Not while they carry something or climb.
            COffHand* offHand = static_cast<COffHand*>(GetItemByClass(CItem::sOffHandClass));
            const SPlayerStats* stats = static_cast<const SPlayerStats*>(GetActorStats());
            const bool busy = (offHand && offHand->GetOffHandState() != eOHS_INIT_STATE) || (stats && (stats->isOnLadder || stats->inFreefall.Value() > 0));
            UpdateLostItem(*inventory, alive && !busy, frameTime);
            if (alive && m_spawnAge > 2.0f && m_spawnAge < 15.0f && !inventory->GetCurrentItem() && !busy &&
                (m_died || !GetHolsteredItem()) &&
                !GetLinkedVehicle() && inventory->GetCount() > 0 && !CCoopRevive::Downed(GetEntityId()) &&
                !g_pGame->GetIGameFramework()->GetIViewSystem()->IsPlayingCutScene())
            {
                m_spawnAge = 15.0f;
                IItem* away = GetHolsteredItem();
                const bool holstered = away != nullptr;
                if (away) HolsterItem(false);
                TakeAnyItem();
                CryLogAlways("[SplitScreen] empty hands after spawn: took %s (put away before: %d)", GetCurrentItem() ? GetCurrentItem()->GetEntity()->GetClass()->GetName() : "nothing", holstered ? 1 : 0);
            }
        }
        if (SplitScreen::Enabled()) UpdateBareHands(*inventory, frameTime);
        const EntityId current = inventory->GetCurrentItem();
        if (current != m_sentItem)
        {
            m_sentItem = current;
            GetGameObject()->ChangedNetworkState(ASPECT_CURRENT_ITEM);
        }
        return;
    }
    if (gEnv->bServer && SplitScreen::AutoStartPlayers() > 0) UpdateServerHands(*inventory, frameTime);
    // A passenger whose hands are empty in their own window, and something here has drawn their gun again after
    // that had arrived: it was seen in their hands for the whole ride (test187, test198).
    if (!m_netItemPending && !gEnv->bServer && !m_netItem && PersonalItem(*this, inventory->GetCurrentItem()))
    {
        m_netItemPending = true;
        m_netItemLogged = true;
        m_netItemAge = 0;
        m_netItemRetry = 0.5f;
    }
    if (!m_netItemPending)
        return;
    m_netItemAge += frameTime;
    m_netItemRetry -= frameTime;
    if (m_netItemRetry > 0)
        return;
    m_netItemRetry = 0.25f;
    ApplyNetItem();
    if (m_netItemPending && m_netItemAge >= 10.0f)
    {
        CryLogAlways("[CrysisCoop] ITEM sync gave up actor=%u channel=%u item=%u current=%u",
            GetEntityId(), GetChannelId(), m_netItem, inventory->GetCurrentItem());
        m_netItemPending = false;
    }
}

bool CCoopPlayer::UpdateStance()
{
    // Downed: prone only until the ragdoll takes over (CCoopRevive). Up again, the forced prone
    // must not outlive it: a remote player's input does not resend an unchanged stand.
    const bool downed = gEnv->bMultiplayer && GetHealth() > 0 && CCoopRevive::Downed(GetEntityId());
    if (downed && GetGameObject()->GetAspectProfile(eEA_Physics) != eAP_Sleep) m_desiredStance = STANCE_PRONE;
    else if (!downed && m_downedStance && m_desiredStance == STANCE_PRONE) m_desiredStance = STANCE_STAND;
    m_downedStance = downed;
    return CPlayer::UpdateStance();
}

bool CCoopPlayer::SetAspectProfile(EEntityAspects aspect, uint8 profile)
{
    const uint8 before = GetGameObject()->GetAspectProfile(eEA_Physics);
    // Killed while asleep: CActor only lets the fall-and-play skeleton go limp, which leaves the
    // skeleton in its fall-and-play mode through the respawn; every other peer then sees the
    // player bent over. Wake the skeleton out of it first, then die as from standing.
    if (aspect == eEA_Physics && profile == eAP_Ragdoll && before == eAP_Sleep)
        CPlayer::SetAspectProfile(aspect, eAP_Alive);
    const bool result = CPlayer::SetAspectProfile(aspect, profile);
    if (aspect != eEA_Physics) return result;
    if (CoopSleep::WokeWithoutStandUp(GetEntityId())) m_stats.isStandingUp = false;
    if (before == eAP_Linked && profile == eAP_Alive && m_pAnimatedCharacter && !GetLinkedEntity() && !GetLinkedVehicle())
    {
        m_pAnimatedCharacter->RequestPhysicalColliderMode(eColliderMode_Undefined, eColliderModeLayer_Game, "CoopPlayer::Unlink");
        m_pAnimatedCharacter->ForceRefreshPhysicalColliderMode();
    }
    // CActor::RagDollize(true) forces the animation graph into "FallAndPlay"; only a stand-up
    // leaves it. A player who dies from it and respawns keeps the forced state otherwise, and
    // every other peer sees them lying and sliding along while they walk.
    if (profile == eAP_Sleep) m_fallAndPlay = true;
    IPhysicalEntity* physics = GetEntity()->GetPhysics();
    if (before == eAP_Sleep && profile == eAP_Alive && (!physics || physics->GetType() != PE_LIVING))
        StandUpWithoutAnimation();
    return result;
}

void CCoopPlayer::StandUpWithoutAnimation()
{
    // The wake-up (CActor::SetAspectProfile) asks the skeleton for its stand-up, which needs the
    // animations a headless server does not load: the body stays a ragdoll whose profile says
    // alive. The network then drops this player's living snapshots on the server, which keeps
    // its own sliding ragdoll's place for them and hands it to every other peer. Stand up
    // upright where the body lies, as StandUp's delta does, with the living body at once.
    const Vec3 pos = GetEntity()->GetWorldPos();
    const float yaw = Ang3(GetViewRotation()).z;
    GetEntity()->SetWorldTM(Matrix34::Create(Vec3(1, 1, 1), Quat::CreateRotationZ(yaw), pos));
    m_stats.isRagDoll = false;
    m_stats.isStandingUp = false;
    m_stats.followCharacterHead = 0;
    Physicalize();
    PostPhysicalize();
    if (m_pAnimatedCharacter)
    {
        m_pAnimatedCharacter->ForceTeleportAnimationToEntity();
        m_pAnimatedCharacter->ForceRefreshPhysicalColliderMode();
    }
    CryLogAlways("[CrysisCoop] REVIVE stand-up without animation player=%s x=%.3f y=%.3f z=%.3f",
        GetEntity()->GetName(), pos.x, pos.y, pos.z);
}

bool CCoopPlayer::StandUpHeadView(Vec3& position, Quat& rotation)
{
    // CPlayerView::ViewFollowCharacterFirstPerson: the eyes and the head bone's turn.
    ICharacterInstance* character = GetEntity()->GetCharacter(0);
    const int head = GetBoneID(BONE_HEAD);
    if (!character || head < 0) return false;
    const Matrix34 slot(GetEntity()->GetSlotWorldTM(0));
    position = slot * GetLocalEyePos();
    const Matrix33 headLocal(character->GetISkeletonPose()->GetAbsJointByID(head).q.GetNormalized());
    rotation = Quat(Matrix33(slot) * headLocal * Matrix33::CreateRotationY(gf_PI * 0.5f)).GetNormalized();
    return true;
}

void CCoopPlayer::UpdateView(SViewParams& params)
{
    // Single player keeps following the head through the stand-up and turns the player's view
    // with it. In multiplayer the view's rotation steers the entity, which turns the head again,
    // and the view spins. Here the view stays on the body's yaw, so the entity holds still, and
    // only the camera follows the eyes and the head, as it does while lying down.
    // The dedicated server fakes a view update for remote players (CPlayer::Update): own view only.
    if (!IsClient())
    {
        CPlayer::UpdateView(params);
        return;
    }
    const bool standingUp = gEnv->bMultiplayer && m_stats.isStandingUp && GetHealth() > 0 &&
        !IsThirdPerson() && !m_stats.isOnLadder && !GetLinkedVehicle();
    if (standingUp && m_stats.followCharacterHead.Value() == 1)
    {
        m_stats.followCharacterHead = 0;
        SetViewRotation(Quat::CreateRotationZ(Ang3(GetEntity()->GetWorldRotation()).z));
    }
    CPlayer::UpdateView(params);
    Vec3 position;
    Quat rotation;
    if (standingUp && StandUpHeadView(position, rotation))
    {
        m_standUpBlend = 1;
        m_standUpPosition = position;
        m_standUpRotation = rotation;
    }
    else if (m_standUpBlend > 0 && GetHealth() > 0 && !IsThirdPerson())
    {
        // Up: from the head's last view into the player's own eyes, without a jump.
        m_standUpBlend = max(0.0f, m_standUpBlend - gEnv->pTimer->GetFrameTime() / 0.3f);
        const float weight = m_standUpBlend * m_standUpBlend * (3 - 2 * m_standUpBlend);
        position = Vec3::CreateLerp(params.position, m_standUpPosition, weight);
        rotation = Quat::CreateSlerp(params.rotation, m_standUpRotation, weight);
    }
    else
    {
        m_standUpBlend = 0;
        return;
    }
    params.position = position;
    params.rotation = rotation;
    params.nearplane = 0.1f;
}

void CCoopPlayer::UpdateFallAndPlay()
{
    // Up and alive again (stood up, or respawned after dying from the fall): the graph follows
    // its inputs instead of the forced fall.
    if (!m_fallAndPlay || GetHealth() <= 0 || m_stats.isStandingUp || m_stats.isRagDoll ||
        GetGameObject()->GetAspectProfile(eEA_Physics) != eAP_Alive)
        return;
    m_fallAndPlay = false;
    if (IAnimationGraphState* graph = GetAnimationGraphState())
    {
        graph->ClearForcedStates();
        graph->Hurry();
    }
}

void CCoopPlayer::UpdateServerFootsteps(float frameTime)
{
    if (!gEnv->bServer || !gEnv->pAISystem || !CoopCombat::Active() || frameTime <= 0.0f)
        return;
    if (GetHealth() <= 0 || GetSpectatorMode() || CCoopRevive::Downed(GetEntityId()) ||
        GetLinkedVehicle() || GetLinkedEntity() || m_stats.inZeroG || m_stats.inFreefall.Value() != 0 ||
        m_stats.onGround <= 0.0f)
    {
        m_footstepTracked = false;
        m_footstepDist = 0.0f;
        return;
    }
    const Vec3 pos = GetEntity()->GetWorldPos();
    if (!m_footstepTracked)
    {
        m_footstepPos = pos;
        m_footstepTracked = true;
        return;
    }
    const Vec2 step(pos.x - m_footstepPos.x, pos.y - m_footstepPos.y);
    const float moved = step.GetLength();
    m_footstepPos = pos;
    if (moved > 5.0f)
    {
        m_footstepDist = 0.0f;
        return;
    }
    m_footstepDist += moved;
    const EStance stance = GetStance();
    const float stride = stance == STANCE_PRONE ? 0.9f :
        (stance == STANCE_CROUCH ? 1.1f : (m_stats.bSprinting ? 1.9f : 1.4f));
    if (m_footstepDist < stride) return;
    m_footstepDist -= stride;

    const float speed = max(m_stats.speedFlat, moved / frameTime);
    const float relativeSpeed = speed / 7.0f;
    if (relativeSpeed <= 0.03f) return;

    float pseudoSpeed = speed > 0.1f ? CalculatePseudoSpeed(m_stats.bSprinting) : 0.0f;
    float footstepRadius = 20.0f;
    float proneMult = 0.2f;
    float crouchMult = 0.5f;
    float movingMult = 2.5f;
    if (IMaterialManager* mm = gEnv->p3DEngine ? gEnv->p3DEngine->GetMaterialManager() : nullptr)
        if (ISurfaceType* surface = mm->GetSurfaceTypeManager()->GetSurfaceType(m_stats.groundMaterialIdx))
            if (const ISurfaceType::SSurfaceTypeAIParams* aiParams = surface->GetAIParams())
            {
                footstepRadius = aiParams->fFootStepRadius;
                crouchMult = aiParams->crouchMult;
                proneMult = aiParams->proneMult;
                movingMult = aiParams->movingMult;
            }
    if (stance == STANCE_CROUCH)
        footstepRadius *= crouchMult;
    else if (stance == STANCE_PRONE)
        footstepRadius *= proneMult;
    else if (relativeSpeed > 0.1f)
    {
        const float u = clamp_tpl(pseudoSpeed - 1.0f, 0.0f, 2.0f) / 2.0f;
        footstepRadius *= 1.0f + (movingMult - 1.0f) * u;
    }
    if (CNanoSuit* suit = GetNanoSuit())
        footstepRadius *= suit->GetCloak()->GetSoundDamp();
    if (footstepRadius > 0.1f)
        gEnv->pAISystem->SoundEvent(pos, footstepRadius, AISE_MOVEMENT, GetEntity()->GetAI());
}

bool CCoopPlayer::Init(IGameObject* object)
{
    const ICmdLine* command = gEnv->pSystem->GetICmdLine();
    const ICmdLineArg* probe = command->FindArg(eCLAT_Pre, "coop_aiprobe");
    m_syncEnabled = ((probe && probe->GetIValue() >= 0 && probe->GetIValue() <= 2) ||
        CoopMode::Ai()) && !command->FindArg(eCLAT_Pre, "coop_netprobe");
    return CPlayer::Init(object);
}

void CCoopPlayer::Update(SEntityUpdateContext& context, int slot)
{
    CPlayer::Update(context, slot);
    UpdateItemSync(context.fFrameTime);
    UpdateFallAndPlay();
    UpdateVehicleSeat(context.fFrameTime);
    // Sound cleanup must not depend on owning fists or running their FP effects.
    // This also covers ordinary falls in every campaign level.
    // State 3 is still falling while the parachute opens; native audio ends at 2.
    const bool falling = m_stats.inFreefall.Value() == 1 || m_stats.inFreefall.Value() == 3;
    if (!falling && GetNanoSuit() && (m_wasFreefall || GetNanoSuit()->GetSoundIsPlaying(ESound_FreeFall)))
        GetNanoSuit()->PlaySound(ESound_FreeFall, 1, true);
    m_wasFreefall = falling;
    if (IsClient()) static_cast<CCoopGame*>(g_pGame)->Intro().UpdateScreenEffects();
    if (!m_syncEnabled || !gEnv->bServer) return;
    UpdateServerFootsteps(context.fFrameTime);
    IAIObject* object = GetEntity()->GetAI();
    IAIActor* ai = object ? object->CastToIAIActor() : nullptr;
    CNanoSuit* suit = GetNanoSuit();
    if (!ai || !suit)
    {
        m_loggedAI = nullptr;
        return;
    }

    const int cloakState = suit->GetCloak()->GetState();
    // Match BasicActor:OnCloaking: normal/refraction cloak hides the silhouette;
    // temperature cloak does not. Hearing, proximity and combat memory stay native.
    // A downed player is out of sight too (CCoopRevive).
    const float expected = (cloakState == CLOAKMODE_CHAMELEON || cloakState == CLOAKMODE_REFRACTION ||
        CCoopRevive::Downed(GetEntityId())) ? 1.0f : 0.0f;
    AgentParameters parameters = ai->GetParameters();
    const float before = parameters.m_fCloakScale;
    const float targetBefore = parameters.m_fCloakScaleTarget;
    if (before != expected || targetBefore != expected)
    {
        parameters.m_fCloakScale = expected;
        parameters.m_fCloakScaleTarget = expected;
        ai->SetParameters(parameters);
    }

    m_logTimer -= context.fFrameTime;
    if (m_loggedAI != ai || m_loggedCloakState != cloakState || m_logTimer <= 0)
    {
        CryLogAlways("[CrysisCoop] AI cloak channel=%u suitMode=%d state=%d before=%.3f targetBefore=%.3f expected=%.3f applied=%.3f target=%.3f",
            GetChannelId(), static_cast<int>(suit->GetMode()), cloakState, before, targetBefore,
            expected, ai->GetParameters().m_fCloakScale, ai->GetParameters().m_fCloakScaleTarget);
        m_loggedAI = ai;
        m_loggedCloakState = cloakState;
        m_logTimer = 1.0f;
    }
}

// A place on the ground (or the water) beside a vehicle, one without another player if there is any.
bool CCoopPlayer::PlaceBeside(IEntity* vehicle, Vec3& pos) const
{
    if (!gEnv->pPhysicalWorld) return false;
    AABB box;
    vehicle->GetWorldBounds(box);
    const Matrix34& tm = vehicle->GetWorldTM();
    const Vec3 right = tm.GetColumn0().GetNormalizedSafe(Vec3(1, 0, 0)), forward = tm.GetColumn1().GetNormalizedSafe(Vec3(0, 1, 0));
    const Vec3 centre = box.GetCenter();
    const float halfWidth = 0.5f * max(box.max.x - box.min.x, box.max.y - box.min.y);
    const Vec3 sides[] = { -right, right, -forward, forward };
    bool found = false;
    for (const Vec3& side : sides)
    {
        const Vec3 above = centre + side * (halfWidth + 1.2f) + Vec3(0, 0, box.max.z - centre.z + 1.0f);
        ray_hit hit;
        IPhysicalEntity* skip = vehicle->GetPhysics();
        const float reach = box.max.z - box.min.z + 6.0f;
        const bool floor = gEnv->pPhysicalWorld->RayWorldIntersection(above, Vec3(0, 0, -reach),
            ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1, skip ? &skip : nullptr, skip ? 1 : 0) != 0;
        // Water under a boat: the surface, not the sea floor, which the ray does not even reach out on the open sea.
        const float water = gEnv->p3DEngine->GetWaterLevel(&above);
        Vec3 spot;
        if (water < above.z && water > above.z - reach && (!floor || water > hit.pt.z + 0.1f)) spot = Vec3(above.x, above.y, water);
        else
        {
            if (!floor || hit.pCollider == skip || hit.n.z < 0.6f) continue;
            spot = hit.pt + Vec3(0, 0, 0.1f);
        }
        bool taken = false;
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* other = actors->Next())
            taken = taken || (other != this && other->IsPlayer() && !other->GetLinkedVehicle() && (spot - other->GetEntity()->GetWorldPos()).GetLengthSquared() < 1);
        if (!found || !taken) pos = spot;
        found = true;
        if (!taken) break;
    }
    return found;
}

IEntity* CCoopPlayer::LinkToVehicle(EntityId vehicleId)
{
    const EntityId before = GetLinkedVehicle() ? GetLinkedVehicle()->GetEntityId() : 0;
    if (before && vehicleId != before) SplitTurret::Left(GetEntityId());
    IEntity* linked = CPlayer::LinkToVehicle(vehicleId);
    Vec3 pos = GetEntity()->GetWorldPos();
    // Split-screen: the headless server's exit point often lands on the roof or under the
    // vehicle (US APC, speedboat, jeeps), where the player falls or is crushed. Put the player
    // on the ground beside it instead.
    if (gEnv->bServer && before && !vehicleId && SplitScreen::AutoStartPlayers() > 0)
        if (IEntity* vehicle = gEnv->pEntitySystem->GetEntity(before))
        {
            AABB local;
            vehicle->GetLocalBounds(local);
            // On the roof or underneath: inside the vehicle's own outline, seen from above.
            const Vec3 at = vehicle->GetWorldTM().GetInverted().TransformPoint(pos);
            const bool inside = at.x > local.min.x + 0.1f && at.x < local.max.x - 0.1f && at.y > local.min.y + 0.1f && at.y < local.max.y - 0.1f;
            if (inside && PlaceBeside(vehicle, pos))
            {
                Matrix34 player = GetEntity()->GetWorldTM();
                player.SetTranslation(pos);
                GetEntity()->SetWorldTM(player);
                CryLogAlways("[CrysisCoop] VEHICLE exit moved beside %s", vehicle->GetName());
            }
        }
    // Split-screen: the vehicle's exit point may already hold a teammate who left before;
    // two bodies in one spot fill each other's view. Step aside (server, which owns it).
    if (gEnv->bServer && before && !vehicleId && SplitScreen::AutoStartPlayers() > 1)
    {
        auto mateAt = [this](const Vec3& at) -> IActor*
        {
            IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
            while (IActor* other = actors->Next())
            {
                if (other == this || !other->IsPlayer() || other->GetLinkedVehicle()) continue;
                const Vec3 delta = at - other->GetEntity()->GetWorldPos();
                if (delta.GetLengthSquared2D() <= 0.8f * 0.8f && fabsf(delta.z) <= 1.5f) return other;
            }
            return nullptr;
        };
        if (IActor* mate = mateAt(pos))
        {
            IEntity* vehicle = gEnv->pEntitySystem->GetEntity(before);
            Vec3 side = vehicle ? (pos - vehicle->GetWorldPos()) : Vec3(0, 1, 0);
            side.z = 0;
            side = side.GetLengthSquared() > 0.01f ? side.GetNormalized().Cross(Vec3(0, 0, 1)) : Vec3(1, 0, 0);
            // Along the vehicle, one way then the other: the first spot no other teammate has taken
            // (with four players the next spot may be taken as well) and no wall cuts off.
            // On the floor there: on a slope the same height is in the ground a few metres on, and they fell through it.
            Vec3 free = pos;
            const float steps[] = { 1.2f, -1.2f, 2.4f, -2.4f, 3.6f, -3.6f };
            for (float step : steps)
            {
                Vec3 spot = pos + side * step;
                ray_hit hit;
                const float water = gEnv->p3DEngine->GetWaterLevel(&pos);
                if (pos.z > water + 0.1f)
                {
                    if (!gEnv->pPhysicalWorld->RayWorldIntersection(spot + Vec3(0, 0, 1.8f), Vec3(0, 0, -5), ent_static | ent_terrain,
                        rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1) || hit.n.z < 0.6f) continue;
                    spot.z = hit.pt.z + 0.1f;
                }
                if (mateAt(spot) || gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 1), spot - pos,
                    ent_static | ent_terrain, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)) continue;
                free = spot;
                break;
            }
            pos = free;
            Matrix34 tm = GetEntity()->GetWorldTM();
            tm.SetTranslation(pos);
            GetEntity()->SetWorldTM(tm);
            CryLogAlways("[CrysisCoop] VEHICLE exit moved aside from %s", mate->GetEntity()->GetName());
        }
    }
    // The vehicle stands above the ground, its exit point may lie in it (test171: helicopter, seat 4).
    if (gEnv->bServer && before && !vehicleId && SplitScreen::AutoStartPlayers() > 0)
        if (IEntity* vehicle = gEnv->pEntitySystem->GetEntity(before))
        {
            const Vec3 from = vehicle->GetWorldPos();
            const float ground = gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y);
            ray_hit hit;
            if (pos.z < ground - 0.05f && from.z > gEnv->p3DEngine->GetTerrainElevation(from.x, from.y) - 0.5f &&
                // Not where the terrain has a hole; a vehicle in a tunnel is below the terrain itself.
                gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(pos.x, pos.y, ground + 0.5f), Vec3(0, 0, -1), ent_terrain, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1))
            {
                CryLogAlways("[CrysisCoop] VEHICLE exit lifted %.1f m out of the ground", ground - pos.z);
                pos.z = ground + 0.1f;
                Matrix34 tm = GetEntity()->GetWorldTM();
                tm.SetTranslation(pos);
                GetEntity()->SetWorldTM(tm);
            }
        }
    CryLogAlways("[CrysisCoop] VEHICLE link player=%s local=%d server=%d from=%u to=%u linked=%d pos=%.2f,%.2f,%.2f",
        GetEntity()->GetName(), IsClient() ? 1 : 0, gEnv->bServer ? 1 : 0, before, vehicleId, linked ? 1 : 0, pos.x, pos.y, pos.z);
    // Tell the owner's window, which may not have let its player out (CCoopRules, eFlow_VehicleLeave).
    if (gEnv->bServer && before && !vehicleId && SplitScreen::AutoStartPlayers() > 0)
        if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules()))
        {
            string at;
            at.Format("%.3f,%.3f,%.3f", pos.x, pos.y, pos.z);
            rules->GotOut(GetEntityId(), before);
            rules->SendFlowEvent(CCoopRules::eFlow_VehicleLeave, GetEntity()->GetName(), at);
        }
    return linked;
}

void CCoopPlayer::UpdateVehicleSeat(float frameTime)
{
    // The owning client sometimes stays in its seat after the server let it out (its own
    // copy of the exit point is blocked by a teammate): the seat, as the server
    // replicates it, no longer holds this player. Leave it after a moment.
    IVehicle* vehicle = GetLinkedVehicle();
    if (gEnv->bServer || !IsClient() || !vehicle || vehicle->GetSeatForPassenger(GetEntityId()))
    {
        m_seatLost = 0;
        return;
    }
    m_seatLost += frameTime;
    if (m_seatLost < 1.0f) return;
    m_seatLost = 0;
    CryLogAlways("[CrysisCoop] VEHICLE seat lost player=%s vehicle=%s: leaving locally",
        GetEntity()->GetName(), vehicle->GetEntity()->GetName());
    LinkToVehicle(0);
}
