# Deselect items before the network inventory clear loses their IDs. In the
# death-camera path Revive may select the old fists before ClClearInventory
# arrives. Clear alone leaves those fists rendering and animating the same arms
# as the new weapon, even though they are no longer in the inventory.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/Actor.cpp" coop_actor_source)
string(REPLACE "\r\n" "\n" coop_actor_source "${coop_actor_source}")
set(coop_actor_old [=[IMPLEMENT_RMI(CActor, ClClearInventory)
{
	GetInventory()->Clear();

	return true;
}]=])
set(coop_actor_new [=[IMPLEMENT_RMI(CActor, ClClearInventory)
{
	IInventory* inventory = GetInventory();
	if (inventory)
	{
		for (int i = 0; i < inventory->GetCount(); ++i)
			if (CItem* item = GetItem(inventory->GetItem(i)))
				if (item->IsSelected())
					item->Select(false);
		inventory->Clear();
	}

	return true;
}]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor inventory clear patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
# A unique item (fists, hands, cloak) that comes while the old one of its kind is still here is not taken into
# the inventory. When the server has replaced it, the old one goes a moment later and the player has none.
set(coop_actor_old [=[		pItem->PickUp(GetEntityId(), params.sound, params.select);

		const char *displayName=pItem->GetDisplayName();]=])
set(coop_actor_new [=[		pItem->PickUp(GetEntityId(), params.sound, params.select);
		if (!gEnv->bServer && GetInventory() && GetInventory()->FindItem(params.itemId) < 0)
			CoopItems::NotTaken(GetEntityId(), params.itemId);

		const char *displayName=pItem->GetDisplayName();]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor pick-up patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
# The campaign has no "you died"/"you killed" battle log lines.
set(coop_actor_old [=[#include "StdAfx.h"]=])
set(coop_actor_new [=[#include "StdAfx.h"
#include "CoopCombat.h"
#include "CoopSleep.h"
namespace CoopItems { void NotTaken(EntityId actor, EntityId item); }]=])
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
set(coop_actor_old [=[	if (IsClient())
	{
		IActor *pActor=shooterId?]=])
set(coop_actor_new [=[	if (CoopCombat::Active())
		;
	else if (IsClient())
	{
		IActor *pActor=shooterId?]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor kill message patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
# A pair of pistols is one weapon: its master. Selecting by class name could pick the
# slave (one pistol shown while the other key gives two), and a dropped slave never
# reaches the clients (CItem::Drop sends the master only), leaving each machine with
# a different inventory. Both go to the master, which drops the slave over the network.
set(coop_actor_old [=[	EntityId itemId = pInventory->GetItemByClass(pClass);
	IItem *pItem = m_pItemSystem->GetItem(itemId);

	if (pItem)
		SelectItem(pItem->GetEntityId(), keepHistory);]=])
set(coop_actor_new [=[	EntityId itemId = pInventory->GetItemByClass(pClass);
	IItem *pItem = m_pItemSystem->GetItem(itemId);
	if (pItem && pItem->GetDualWieldMasterId() && m_pItemSystem->GetItem(pItem->GetDualWieldMasterId()))
		pItem = m_pItemSystem->GetItem(pItem->GetDualWieldMasterId());

	if (pItem)
		SelectItem(pItem->GetEntityId(), keepHistory);]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor select-by-name patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
set(coop_actor_old [=[bool CActor::DropItem(EntityId itemId, float impulseScale, bool selectNext, bool bydeath)
{
	CItem *pItem = static_cast<CItem*>(m_pItemSystem->GetItem(itemId));
	if (!pItem)
		return false;]=])
set(coop_actor_new [=[bool CActor::DropItem(EntityId itemId, float impulseScale, bool selectNext, bool bydeath)
{
	CItem *pItem = static_cast<CItem*>(m_pItemSystem->GetItem(itemId));
	if (pItem && pItem->GetDualWieldMasterId() && m_pItemSystem->GetItem(pItem->GetDualWieldMasterId()))
	{
		itemId = pItem->GetDualWieldMasterId();
		pItem = static_cast<CItem*>(m_pItemSystem->GetItem(itemId));
	}
	if (!pItem)
		return false;]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor drop patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
# A request for an item the server has already removed or given to someone else
# (a late request, a pickup it refused) is stale: failing the RMI disconnects the
# client. Ignore it, and drop only what this actor holds, a pair through its master.
set(coop_actor_old [=[	CItem *pItem = GetItem(params.itemId);
	if (!pItem)
	{
		GameWarning("[gamenet] Failed to drop item. Item not found!");
		return false;
	}

	//CryLogAlways("%s::SvRequestDropItem(%s)", GetEntity()->GetName(), pItem->GetEntity()->GetName());]=])
set(coop_actor_new [=[	CItem *pItem = GetItem(params.itemId);
	if (pItem && pItem->GetDualWieldMasterId() && GetItem(pItem->GetDualWieldMasterId()))
		pItem = GetItem(pItem->GetDualWieldMasterId());
	if (!pItem || pItem->GetOwnerId() != GetEntityId())
	{
		GameWarning("[gamenet] Failed to drop item. Item not found!");
		return true;
	}

	//CryLogAlways("%s::SvRequestDropItem(%s)", GetEntity()->GetName(), pItem->GetEntity()->GetName());]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor drop request patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
# Campaign players do not enter non-forced fall-and-play (e.g. from collisions).
set(coop_actor_old [=[	// player doesn't fall in single-player for now
	if(IsPlayer() && !gEnv->bMultiplayer)
		if(!forceFall)
			return;]=])
set(coop_actor_new [=[	// player doesn't fall in single-player for now
	if(IsPlayer() && (!gEnv->bMultiplayer || CoopCombat::Active()))
		if(!forceFall)
			return;]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor Fall patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
# StandUp revives the living entity the skeleton fell from; when that entity is gone
# (Ragdoll then Sleep on a loading client, a body rebuilt while asleep) it reads freed
# memory. Wake such an actor as from a ragdoll instead (CoopSleep.h).
set(coop_actor_old [=[				// if we were asleep, we just want to wakeup
				if (profile==eAP_Alive && (m_currentPhysProfile==eAP_Sleep))
				{]=])
set(coop_actor_new [=[				// if we were asleep, we just want to wakeup
				const bool coopWake = profile==eAP_Alive && (m_currentPhysProfile==eAP_Sleep);
				if (coopWake && CoopSleep::CanStandUp(GetEntity()))
				{]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor wake-up patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
set(coop_actor_old [=[				else
				{
					Physicalize(wasFrozen?STANCE_PRONE:STANCE_NULL);
]=])
set(coop_actor_new [=[				else
				{
					if (coopWake)
						CoopSleep::Upright(GetEntity());
					Physicalize(wasFrozen?STANCE_PRONE:STANCE_NULL);
					if (coopWake)
					{
						if (IAnimationGraphState *coopGraph=GetAnimationGraphState())
						{
							coopGraph->ClearForcedStates();
							coopGraph->Hurry();
						}
						if (m_pAnimatedCharacter)
						{
							m_pAnimatedCharacter->ForceTeleportAnimationToEntity();
							m_pAnimatedCharacter->ForceRefreshPhysicalColliderMode();
						}
						NotifyLeaveFallAndPlay();
					}
]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor wake-up fallback patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
set(coop_actor_old [=[		case eAP_Sleep:
			RagDollize(true);
			res=true;
			break;]=])
set(coop_actor_new [=[		case eAP_Sleep:
			{
				IPhysicalEntity *coopBody=GetEntity()->GetPhysics();
				const bool coopFromLiving=coopBody && coopBody->GetType()==PE_LIVING;
				RagDollize(true);
				CoopSleep::Fell(GetEntity(), coopFromLiving);
			}
			res=true;
			break;]=])
string(FIND "${coop_actor_source}" "${coop_actor_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned Actor sleep patch no longer matches its source.")
endif()
string(REPLACE "${coop_actor_old}" "${coop_actor_new}" coop_actor_source "${coop_actor_source}")
set(COOP_ACTOR "${CMAKE_BINARY_DIR}/generated/Actor.cpp")
set(coop_previous_actor_source "")
if(EXISTS "${COOP_ACTOR}")
    file(READ "${COOP_ACTOR}" coop_previous_actor_source)
endif()
if(NOT coop_previous_actor_source STREQUAL coop_actor_source)
    file(WRITE "${COOP_ACTOR}" "${coop_actor_source}")
endif()
