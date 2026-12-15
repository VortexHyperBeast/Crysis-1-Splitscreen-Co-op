# Restore the SDK's single-player weapon safety in co-op without modifying
# the pinned checkout. Each fragment is checked before generating a source.
function(coop_combat_replace variable old new)
    string(FIND "${${variable}}" "${old}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned combat patch no longer matches: ${old}")
    endif()
    string(REPLACE "${old}" "${new}" patched "${${variable}}")
    set(${variable} "${patched}" PARENT_SCOPE)
endfunction()

foreach(unit Item ItemResource Weapon WeaponClientServer WeaponEvent Single Rapid Shotgun Bullet HUD/HUDCrosshair Melee OffHand VehicleWeapon GameRulesClientServer AmmoPickup Rocket FreezingBeam)
    file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/${unit}.cpp" source)
    string(REPLACE "\r\n" "\n" source "${source}")
    coop_combat_replace(source "#include \"StdAfx.h\"" "#include \"StdAfx.h\"\n#include \"CoopCombat.h\"")
    if(unit STREQUAL "Item")
        # A pistol removed while paired (the server takes it, or its entity goes away
        # before the other's pickup is undone) left its partner pointing at nothing: one
        # pistol drawn as a pair, which the offhand and the drop then treat as two.
        coop_combat_replace(source
            "CItem::~CItem()
{
"
            "CItem::~CItem()
{
	CoopCombat::ClearItemPickup(GetEntityId());
	if (m_dualWieldMasterId || m_dualWieldSlaveId)
	{
		CItem *pPartner = static_cast<CItem *>(m_pItemSystem->GetItem(m_dualWieldMasterId ? m_dualWieldMasterId : m_dualWieldSlaveId));
		m_dualWieldMasterId = m_dualWieldSlaveId = 0;
		if (pPartner && pPartner != this)
		{
			pPartner->m_dualWieldMasterId = pPartner->m_dualWieldSlaveId = 0;
			pPartner->ResetDualWield();
		}
	}

")
        # Keep an item physics-disabled on a client while its offhand reach or pickup
        # request is in flight, and keep a dropped/exchanged weapon out of player
        # collisions on the server and the clients while flying (CItem::Drop's
        # IgnoreCollision covers only its owner on the server) and while it overlaps one.
        coop_combat_replace(source
            "\t\t\t\tGetEntity()->Physicalize(params);\n\n\t\t\t\treturn true;\n\t\t\t}\n\t\t\tbreak;"
            "\t\t\t\tGetEntity()->Physicalize(params);\n\t\t\t\tif (!IsServer() && CoopCombat::IsPickingUpItem(GetEntityId()))\n\t\t\t\t\tCoopCombat::KeepItemPickupDisabled(GetEntity(), false);\n\n\t\t\t\treturn true;\n\t\t\t}\n\t\t\tbreak;")
        coop_combat_replace(source
            "\t\t\t\t\taction.bAwake = m_ownerId!=0;\n\t\t\t\t\tpPhysics->Action(&action);\n\t\t\t\t}\n\t\t\t}\n\t\t\treturn true;"
            "\t\t\t\t\taction.bAwake = m_ownerId!=0;\n\t\t\t\t\tpPhysics->Action(&action);\n\t\t\t\t}\n\t\t\t\tif (!IsServer())\n\t\t\t\t{\n\t\t\t\t\tif (CoopCombat::IsPickingUpItem(GetEntityId()))\n\t\t\t\t\t\tCoopCombat::KeepItemPickupDisabled(GetEntity(), false);\n\t\t\t\t\telse if (m_ownerId || m_stats.flying)\n\t\t\t\t\t\tCoopCombat::SetDroppedItemPlayerCollision(GetEntity(), false);\n\t\t\t\t}\n\t\t\t}\n\t\t\treturn true;")
        coop_combat_replace(source
            "\t\t\tcase eIT_Flying:\n\t\t\t\tm_stats.flying = false;\n\t\t\t\tif (IsServer())\n\t\t\t\t\tIgnoreCollision(false);\n"
            "\t\t\tcase eIT_Flying:\n\t\t\t\tm_stats.flying = false;\n\t\t\t\tif (IsServer())\n\t\t\t\t\tIgnoreCollision(false);\n\t\t\t\tCoopCombat::SetDroppedItemPlayerCollision(GetEntity(), true);\n")
        coop_combat_replace(source
            "\t\tpEPP->SerializeTyped( ser, type, pflags );\n\t}\n\treturn true;"
            "\t\tpEPP->SerializeTyped( ser, type, pflags );\n\t\tif (ser.IsReading() && CoopCombat::IsPickingUpItem(GetEntityId()))\n\t\t\tCoopCombat::KeepItemPickupDisabled(GetEntity(), true);\n\t}\n\treturn true;")
        coop_combat_replace(source
            "\tif (gEnv->bServer)\n\t\tIgnoreCollision(true);\n"
            "\tif (gEnv->bServer)\n\t\tIgnoreCollision(true);\n\telse\n\t\tCoopCombat::ClearItemPickup(GetEntityId());\n\tCoopCombat::SetDroppedItemPlayerCollision(GetEntity(), false);\n")
        coop_combat_replace(source
            "\tGetEntity()->EnablePhysics(false);\n\tPhysicalize(false, false);\n"
            "\tCoopCombat::ClearItemPickup(GetEntityId());\n\tGetEntity()->EnablePhysics(false);\n\tPhysicalize(false, false);\n")
    elseif(unit STREQUAL "ItemResource")
        # Weapon fire sounds report AISE_WEAPON only inside if (pSoundProxy).
        # On a headless server pSoundProxy may be null, and distant sleeping AI
        # within the shot's hearing radius must wake before SoundEvent fires.
        coop_combat_replace(source
            "\t\t\tif (action.sound[sid].airadius > 0.0f)\n\t\t\t{\n\t\t\t\tIEntity\t*pOwner = GetOwner();\n\t\t\t\t// associate sound event with vehicle if the shooter is in a vehicle (tank cannon shot, etc)\n\t\t\t\tIAIObject\t*pAIOwner = pOwner ? pOwner->GetAI() : NULL;\n\t\t\t\tCActor *pOwnerActor = GetOwnerActor();\n\t\t\t\tif(pOwnerActor)\n\t\t\t\t{\n\t\t\t\t\tIVehicle* pOvnerVehicle = pOwnerActor->GetLinkedVehicle();\n\t\t\t\t\tif(pOvnerVehicle && pOvnerVehicle->GetEntity() && pOvnerVehicle->GetEntity()->GetAI())\n\t\t\t\t\t\tpAIOwner = pOvnerVehicle->GetEntity()->GetAI();\n\t\t\t\t}\n\t\t\t\tif (gEnv->pAISystem)\n\t\t\t\t\tgEnv->pAISystem->SoundEvent(GetEntity()->GetWorldPos(), action.sound[sid].airadius, AISE_WEAPON, pAIOwner);\n\t\t\t}\n\t\t}\n\t}"
            "\t\t\tif (action.sound[sid].airadius > 0.0f && !(gEnv->bServer && CoopCombat::Active()))\n\t\t\t{\n\t\t\t\tIEntity\t*pOwner = GetOwner();\n\t\t\t\t// associate sound event with vehicle if the shooter is in a vehicle (tank cannon shot, etc)\n\t\t\t\tIAIObject\t*pAIOwner = pOwner ? pOwner->GetAI() : NULL;\n\t\t\t\tCActor *pOwnerActor = GetOwnerActor();\n\t\t\t\tif(pOwnerActor)\n\t\t\t\t{\n\t\t\t\t\tIVehicle* pOvnerVehicle = pOwnerActor->GetLinkedVehicle();\n\t\t\t\t\tif(pOvnerVehicle && pOvnerVehicle->GetEntity() && pOvnerVehicle->GetEntity()->GetAI())\n\t\t\t\t\t\tpAIOwner = pOvnerVehicle->GetEntity()->GetAI();\n\t\t\t\t}\n\t\t\t\tif (gEnv->pAISystem)\n\t\t\t\t\tgEnv->pAISystem->SoundEvent(GetEntity()->GetWorldPos(), action.sound[sid].airadius, AISE_WEAPON, pAIOwner);\n\t\t\t}\n\t\t}\n\t\tif (gEnv->bServer && CoopCombat::Active() && action.sound[sid].airadius > 0.0f)\n\t\t\tCoopCombat::OnServerWeaponSound(GetEntity(), GetOwner(), action.sound[sid].airadius);\n\t}")
    elseif(unit STREQUAL "Weapon")
        coop_combat_replace(source
            "\tif(gEnv->bMultiplayer || IsDualWieldSlave())\n"
            "\tif((gEnv->bMultiplayer && !CoopCombat::Active()) || IsDualWieldSlave())\n")
        coop_combat_replace(source
            "\tbool IsFriendlyEntity(IEntity* pEntity, IActor* pAI, IActor* pPlayer)\n\t{"
            "\tbool IsFriendlyEntity(IEntity* pEntity, IActor* pAI, IActor* pPlayer)\n\t{\n\t\tif (CoopCombat::Active()) return CoopCombat::ShouldLowerWeapon(pEntity, pPlayer);")
    elseif(unit STREQUAL "WeaponClientServer")
        # A scene's prop weapon exists on this client alone (CCoopRules::SpawnSceneItems).
        # Its requests (fire, shot, reload) stay local; the server knows no such object.
        coop_combat_replace(source
            "	IActor *pActor=m_pGameFramework->GetClientActor();

	if ((!pActor || pActor->IsClient()) && IsClient())"
            "	if (GetEntity()->GetFlags() & ENTITY_FLAG_CLIENT_ONLY)
		return;

	IActor *pActor=m_pGameFramework->GetClientActor();

	if ((!pActor || pActor->IsClient()) && IsClient())")
        coop_combat_replace(source
            "	IActor *pActor=m_pGameFramework->GetClientActor();
	if ((!pActor || pActor->IsClient()) && IsClient())"
            "	if (GetEntity()->GetFlags() & ENTITY_FLAG_CLIENT_ONLY)
		return;
	IActor *pActor=m_pGameFramework->GetClientActor();
	if ((!pActor || pActor->IsClient()) && IsClient())")
        # A lock names an entity; the Warrior's cannons and hatch are spawned at run
        # time and have a different id on each peer, and the network knows none of them
        # (CoopWarriorMap.h): a lock on one travels as the server's id in the part field.
        coop_combat_replace(source "#include \"CoopCombat.h\"" "#include \"CoopCombat.h\"\n#include \"CoopWarriorMap.h\"")
        coop_combat_replace(source
            "GetGameObject()->InvokeRMI(SvRequestLock(), LockParams(id, partId), eRMI_ToServer);"
            "{ EntityId coopEntity = id; int coopPart = partId; CoopWarrior::EncodeToServer(coopEntity, coopPart);\n\t\t\tGetGameObject()->InvokeRMI(SvRequestLock(), LockParams(coopEntity, coopPart), eRMI_ToServer); }")
        coop_combat_replace(source
            "IMPLEMENT_RMI(CWeapon, ClLock)\n{\n\tif (m_fm)\n\t\tm_fm->Lock(params.entityId, params.partId);"
            "IMPLEMENT_RMI(CWeapon, ClLock)\n{\n\tEntityId coopEntity = params.entityId; int coopPart = params.partId;\n\tCoopWarrior::Decode(coopEntity, coopPart, true);\n\tif (m_fm)\n\t\tm_fm->Lock(coopEntity, coopPart);")
        coop_combat_replace(source
            "\tCHECK_OWNER_REQUEST();\n\n\tif (m_fm)\n\t\tm_fm->Lock(params.entityId, params.partId);\n\n\tGetGameObject()->InvokeRMI(CWeapon::ClLock(), params, eRMI_ToRemoteClients);"
            "\tCHECK_OWNER_REQUEST();\n\n\tEntityId coopEntity = params.entityId; int coopPart = params.partId;\n\tCoopWarrior::Decode(coopEntity, coopPart, false);\n\tif (m_fm)\n\t\tm_fm->Lock(coopEntity, coopPart);\n\n\tCoopWarrior::EncodeFromServer(coopEntity, coopPart);\n\tGetGameObject()->InvokeRMI(CWeapon::ClLock(), LockParams(coopEntity, coopPart), eRMI_ToRemoteClients);")
        # A shooter local to the headless server (an NPC) has already spawned its
        # projectile and spent its ammo in Shoot. Replaying the shot as a network
        # one fired a second projectile and, by clearing the fire mode's shot
        # timer, let the weapon fire every server frame instead of at its rate.
        # Fire modes without ammo (Detonate, Scan, Beam) act in NetShoot alone.
        coop_combat_replace(source
            "\t\t\tNetShootEx(pos, dir, vel, hit, extra, predictionHandle);\n"
            "\t\t\tif (!pAmmoType)\n\t\t\t\tNetShootEx(pos, dir, vel, hit, extra, predictionHandle);\n")
        coop_combat_replace(source
            "\t\t\tNetShoot(hit, predictionHandle);\n"
            "\t\t\tif (!pAmmoType)\n\t\t\t\tNetShoot(hit, predictionHandle);\n")
        # Remote shooters' shots arrive bunched over a real link; the client spaces
        # them at the weapon's fire rate (CoopCombat::QueueRemoteShot).
        coop_combat_replace(source
            "IMPLEMENT_RMI(CWeapon, ClShoot)\n{\n\tNetShoot(params.hit, params.predictionHandle);\n"
            "IMPLEMENT_RMI(CWeapon, ClShoot)\n{\n\tif (!CoopCombat::QueueRemoteShot(this, params.hit, params.predictionHandle))\n\t\tNetShoot(params.hit, params.predictionHandle);\n")
        coop_combat_replace(source
            "\t\tVec3 hit = pEntity->GetWorldTM() * params.hit;\n\t\tNetShoot(hit, params.predictionHandle);\n"
            "\t\tVec3 hit = pEntity->GetWorldTM() * params.hit;\n\t\tif (!CoopCombat::QueueRemoteShot(this, hit, params.predictionHandle))\n\t\t\tNetShoot(hit, params.predictionHandle);\n")
        # The stop arrives on time while those shots still wait; stopping then ended a
        # rapid weapon's fire loop before its last tracers (CoopCombat::DeferRemoteStop).
        coop_combat_replace(source
            "IMPLEMENT_RMI(CWeapon, ClStartFire)\n{\n\tNetStartFire();\n"
            "IMPLEMENT_RMI(CWeapon, ClStartFire)\n{\n\tif (!CoopCombat::CancelRemoteStop(this))\n\t\tNetStartFire();\n")
        coop_combat_replace(source
            "IMPLEMENT_RMI(CWeapon, ClStopFire)\n{\n\tNetStopFire();\n"
            "IMPLEMENT_RMI(CWeapon, ClStopFire)\n{\n\tif (!CoopCombat::DeferRemoteStop(this))\n\t\tNetStopFire();\n")
    elseif(unit STREQUAL "Single")
        # Every peer heats a player's weapon, but only the player's own client stops it on
        # overheat; the others follow its stop. Stopping on their own heat cut the remote
        # gunner's fire loop while that burst's last shots were still landing.
        coop_combat_replace(source
            "\t\t\t\tm_overheat=m_heatingparams.duration;\n\n\t\t\t\tStopFire();\n"
            "\t\t\t\tm_overheat=m_heatingparams.duration;\n\n\t\t\t\tif (!CoopCombat::Active() || (pActor && pActor->IsClient()))\n\t\t\t\t\tStopFire();\n")
        # ServerHit recomputes a hit's damage from GetDamage(distance), which
        # ignored the ai_vs_player_damage that Shoot had set on the projectile.
        coop_combat_replace(source
            "\tfloat damage=m_fireparams.damage-drop;\n"
            "\tfloat baseDamage=m_fireparams.damage;\n\tif (CoopCombat::Active() && m_fireparams.secondary_damage && !(m_pWeapon->GetOwnerActor() && m_pWeapon->GetOwnerActor()->IsPlayer()))\n\t\tbaseDamage=m_fireparams.ai_vs_player_damage;\n\tfloat damage=baseDamage-drop;\n")
        # Lock-on (VTOL and LAW homing missiles) runs on the client, which has no
        # AI to ask IsHostile, and multiplayer's vehicle test compares teams.
        coop_combat_replace(source
            "\tif(!pPlayer)\n\t\treturn false;\n\n  pActor = "
            "\tif(!pPlayer)\n\t\treturn false;\n\n\tif (CoopCombat::Active())\n\t\treturn CoopCombat::IsAutoAimTarget(pEntity, pPlayer);\n\n  pActor = ")
        # A remote shot fires from the weapon's helper. A weapon without that
        # view's geometry (the Troopers' MOAC) has no helper: GetSlotHelperPos
        # gave the item entity's origin, which no hand attachment moves, so the
        # shots left from where the alien had spawned. Fire from the owner's
        # weapon position then, as the shooter's own GetFiringPos does.
        coop_combat_replace(source
            "\t\tif (!m_fireparams.helper[id].empty() && ShootFromHelper(pos, probableHit))\n\t\t\tpos = m_pWeapon->GetSlotHelperPos(slot, m_fireparams.helper[id].c_str(), true);\n\t}"
            "\t\tif (!m_fireparams.helper[id].empty() && ShootFromHelper(pos, probableHit) &&\n\t\t\t(m_pWeapon->GetEntity()->GetStatObj(slot) || m_pWeapon->GetEntity()->GetCharacter(slot)))\n\t\t\tpos = m_pWeapon->GetSlotHelperPos(slot, m_fireparams.helper[id].c_str(), true);\n\t}")
        # Remote player shots run NetShootEx on the server, which never called
        # InitWithAI() (so thrown grenades never registered AIOBJECT_GRENADE or
        # fired GrenadeEvent) or CheckNearMisses (BulletShotEvent). Restore both
        # and wake distant sleeping enemies near the shot ray, as SP Shoot does.
        coop_combat_replace(source
            "\t\tpAmmo->SetParams(m_pWeapon->GetOwnerId(), m_pWeapon->GetHostId(), m_pWeapon->GetEntityId(), m_pWeapon->GetFireModeIdx(GetName()),\n\t\t\tm_fireparams.damage, hitTypeId);\n\t\t\n\t\tif (m_bLocked)"
            "\t\tpAmmo->SetParams(m_pWeapon->GetOwnerId(), m_pWeapon->GetHostId(), m_pWeapon->GetEntityId(), m_pWeapon->GetFireModeIdx(GetName()),\n\t\t\tm_fireparams.damage, hitTypeId);\n\t\tif (gEnv->bServer && CoopCombat::Active())\n\t\t\tpAmmo->InitWithAI();\n\t\t\n\t\tif (m_bLocked)")
        coop_combat_replace(source
            "\t\tm_projectileId = pAmmo->GetEntity()->GetId();\n\t}\n\n\tif (m_pWeapon->IsServer())"
            "\t\tm_projectileId = pAmmo->GetEntity()->GetId();\n\t}\n\n\tif (gEnv->bServer && CoopCombat::Active())\n\t{\n\t\tCoopCombat::OnServerShot(m_pWeapon->GetOwnerId(), pos, dir, WEAPON_HIT_RANGE);\n\t\tCheckNearMisses(hit, pos, dir, WEAPON_HIT_RANGE, 1.0f);\n\t}\n\n\tif (m_pWeapon->IsServer())")
    elseif(unit STREQUAL "Rapid")
        # On a headless server PlayAction returns INVALID_SOUNDID, so UpdateSound
        # would otherwise re-trigger rapid_fire every frame including during spin-down.
        coop_combat_replace(source
            "void CRapid::UpdateSound(float frameTime)\n{\n\tif (m_speed >= 0.00001f)\n\t{\n\t\tif (m_soundId == INVALID_SOUNDID)\n\t\t{\n\t\t\tm_soundId = m_pWeapon->PlayAction(m_rapidactions.rapid_fire, 0, true, CItem::eIPAF_Default&(~CItem::eIPAF_Animation));\n\t\t}"
            "void CRapid::UpdateSound(float frameTime)\n{\n\tif (gEnv->bServer && !gEnv->bClient && CoopCombat::Active())\n\t{\n\t\tif ((m_firing || m_netshooting) && !m_decelerating && CoopCombat::AllowRapidSound(m_pWeapon->GetEntityId()))\n\t\t\tm_pWeapon->PlayAction(m_rapidactions.rapid_fire, 0, true, CItem::eIPAF_Default&(~CItem::eIPAF_Animation));\n\t\treturn;\n\t}\n\tif (m_speed >= 0.00001f)\n\t{\n\t\tif (m_soundId == INVALID_SOUNDID)\n\t\t{\n\t\t\tm_soundId = m_pWeapon->PlayAction(m_rapidactions.rapid_fire, 0, true, CItem::eIPAF_Default&(~CItem::eIPAF_Animation));\n\t\t}")
    elseif(unit STREQUAL "Shotgun")
        # Remote shotgun shots also skip CheckNearMisses (BulletShotEvent) on the server.
        coop_combat_replace(source
            "\tm_pWeapon->OnShoot(m_pWeapon->GetOwnerId(), 0, ammo, pos, dir, vel);\n\n\tif (m_pWeapon->IsServer())"
            "\tif (gEnv->bServer && CoopCombat::Active())\n\t{\n\t\tCoopCombat::OnServerShot(m_pWeapon->GetOwnerId(), pos, dir, WEAPON_HIT_RANGE);\n\t\tCheckNearMisses(hit, pos, dir, WEAPON_HIT_RANGE, m_shotgunparams.spread);\n\t}\n\n\tm_pWeapon->OnShoot(m_pWeapon->GetOwnerId(), 0, ammo, pos, dir, vel);\n\n\tif (m_pWeapon->IsServer())")
    elseif(unit STREQUAL "Bullet")
        # Multiplayer skips BulletHitEvent on both entity and world impacts, leaving
        # enemies unaware of bullets striking near them or their cover.
        coop_combat_replace(source
            "\t\t\t\t// Notify AI\n\t\t\t\tif (gEnv->pAISystem && !gEnv->bMultiplayer)\n\t\t\t\t{\n\t\t\t\t\tIEntity* pShooter = gEnv->pEntitySystem->GetEntity(m_ownerId);\n\t\t\t\t\tif (pShooter)\n\t\t\t\t\t{\n\t\t\t\t\t\tstatic int htMelee = pGameRules->GetHitTypeId(\"melee\");\n\t\t\t\t\t\tif (pShooter && m_hitTypeId != htMelee)\n\t\t\t\t\t\t{\n\t\t\t\t\t\t\tISurfaceType *pSurfaceType = pGameRules->GetHitMaterial(hitInfo.material);\n\t\t\t\t\t\t\tconst ISurfaceType::SSurfaceTypeAIParams* pParams = pSurfaceType ? pSurfaceType->GetAIParams() : 0;\n\t\t\t\t\t\t\tconst float radius = pParams ? pParams->fImpactRadius : 2.5f;\n\t\t\t\t\t\t\tconst float soundRadius = pParams ? pParams->fImpactSoundRadius : 20.0f;\n\t\t\t\t\t\t\tgEnv->pAISystem->BulletHitEvent(pCollision->pt, radius, soundRadius, pShooter->GetAI());\n\t\t\t\t\t\t}\n\t\t\t\t\t}\n\t\t\t\t}"
            "\t\t\t\t// Notify AI\n\t\t\t\tif (gEnv->pAISystem && (!gEnv->bMultiplayer || (gEnv->bServer && CoopCombat::Active())))\n\t\t\t\t{\n\t\t\t\t\tIEntity* pShooter = gEnv->pEntitySystem->GetEntity(m_ownerId);\n\t\t\t\t\tif (pShooter)\n\t\t\t\t\t{\n\t\t\t\t\t\tstatic int htMelee = pGameRules->GetHitTypeId(\"melee\");\n\t\t\t\t\t\tif (pShooter && m_hitTypeId != htMelee)\n\t\t\t\t\t\t{\n\t\t\t\t\t\t\tISurfaceType *pSurfaceType = pGameRules->GetHitMaterial(hitInfo.material);\n\t\t\t\t\t\t\tconst ISurfaceType::SSurfaceTypeAIParams* pParams = pSurfaceType ? pSurfaceType->GetAIParams() : 0;\n\t\t\t\t\t\t\tconst float radius = pParams ? pParams->fImpactRadius : 2.5f;\n\t\t\t\t\t\t\tconst float soundRadius = pParams ? pParams->fImpactSoundRadius : 20.0f;\n\t\t\t\t\t\t\tCoopCombat::OnServerBulletHit(m_ownerId, pCollision->pt, soundRadius);\n\t\t\t\t\t\t\tgEnv->pAISystem->BulletHitEvent(pCollision->pt, radius, soundRadius, pShooter->GetAI());\n\t\t\t\t\t\t}\n\t\t\t\t\t}\n\t\t\t\t}")
        coop_combat_replace(source
            "\t\t\tif (gEnv->pAISystem && !gEnv->bMultiplayer)\n\t\t\t{\n\t\t\t\tIEntity* pShooter = gEnv->pEntitySystem->GetEntity(m_ownerId);\n\t\t\t\tif (pShooter)\n\t\t\t\t{\n\t\t\t\t\tCGameRules *pGameRules = g_pGame->GetGameRules();\n\t\t\t\t\tstatic int htMelee = pGameRules->GetHitTypeId(\"melee\");\n\t\t\t\t\tif (pShooter && m_hitTypeId != htMelee)\n\t\t\t\t\t{\n\t\t\t\t\t\tint material = pGameRules->GetHitMaterialIdFromSurfaceId(pCollision->idmat[1]);\n\t\t\t\t\t\tISurfaceType *pSurfaceType = pGameRules->GetHitMaterial(material);\n\t\t\t\t\t\tconst ISurfaceType::SSurfaceTypeAIParams* pParams = pSurfaceType ? pSurfaceType->GetAIParams() : 0;\n\t\t\t\t\t\tconst float radius = pParams ? pParams->fImpactRadius : 2.5f;\n\t\t\t\t\t\tconst float soundRadius = pParams ? pParams->fImpactSoundRadius : 20.0f;\n\t\t\t\t\t\tgEnv->pAISystem->BulletHitEvent(pCollision->pt, radius, soundRadius, pShooter->GetAI());\n\t\t\t\t\t}\n\t\t\t\t}\n\t\t\t}"
            "\t\t\tif (gEnv->pAISystem && (!gEnv->bMultiplayer || (gEnv->bServer && CoopCombat::Active())))\n\t\t\t{\n\t\t\t\tIEntity* pShooter = gEnv->pEntitySystem->GetEntity(m_ownerId);\n\t\t\t\tif (pShooter)\n\t\t\t\t{\n\t\t\t\t\tCGameRules *pGameRules = g_pGame->GetGameRules();\n\t\t\t\t\tstatic int htMelee = pGameRules->GetHitTypeId(\"melee\");\n\t\t\t\t\tif (pShooter && m_hitTypeId != htMelee)\n\t\t\t\t\t{\n\t\t\t\t\t\tint material = pGameRules->GetHitMaterialIdFromSurfaceId(pCollision->idmat[1]);\n\t\t\t\t\t\tISurfaceType *pSurfaceType = pGameRules->GetHitMaterial(material);\n\t\t\t\t\t\tconst ISurfaceType::SSurfaceTypeAIParams* pParams = pSurfaceType ? pSurfaceType->GetAIParams() : 0;\n\t\t\t\t\t\tconst float radius = pParams ? pParams->fImpactRadius : 2.5f;\n\t\t\t\t\t\tconst float soundRadius = pParams ? pParams->fImpactSoundRadius : 20.0f;\n\t\t\t\t\t\tCoopCombat::OnServerBulletHit(m_ownerId, pCollision->pt, soundRadius);\n\t\t\t\t\t\tgEnv->pAISystem->BulletHitEvent(pCollision->pt, radius, soundRadius, pShooter->GetAI());\n\t\t\t\t\t}\n\t\t\t\t}\n\t\t\t}")
    elseif(unit STREQUAL "WeaponEvent")
        # A strength mode punch costs the single-player 20 energy, not multiplayer's 40.
        coop_combat_replace(source
            "\t\t\t\t\t\tif(gEnv->bMultiplayer)\n\t\t\t\t\t\t\tpSuit->SetSuitEnergy(pSuit->GetSuitEnergy()-40.0f)"
            "\t\t\t\t\t\tif(gEnv->bMultiplayer && !CoopCombat::Active())\n\t\t\t\t\t\t\tpSuit->SetSuitEnergy(pSuit->GetSuitEnergy()-40.0f)")
    elseif(unit STREQUAL "HUD/HUDCrosshair")
        coop_combat_replace(source
            "bool CHUDCrosshair::IsFriendlyEntity(IEntity *pEntity)\n{"
            "bool CHUDCrosshair::IsFriendlyEntity(IEntity *pEntity)\n{\n\tif (CoopCombat::Active()) return CoopCombat::ShouldLowerWeapon(pEntity, g_pGame->GetIGameFramework()->GetClientActor());")
        coop_combat_replace(source
            "    if(!gEnv->bMultiplayer)\n"
            "    if(!gEnv->bMultiplayer || CoopCombat::Active())\n")
    elseif(unit STREQUAL "Melee")
        coop_combat_replace(source
            "\t// Report punch to AI system."
            "\tif (pTarget && CoopCombat::Active() && CoopCombat::DamageScale(m_pWeapon->GetOwnerId(), pTarget->GetId()) == 0)\n\t{\n\t\tm_noImpulse = true;\n\t\treturn;\n\t}\n\n\t// Report punch to AI system.")
    elseif(unit STREQUAL "OffHand")
        # Picking up an item plays the campaign's offhand reach (pickup_weapon_left)
        # before the request goes to the server; multiplayer skips it.
        coop_combat_replace(source
            "\t//No animation in MP\n\tif(gEnv->bMultiplayer)\n"
            "\t//No animation in MP\n\tif(gEnv->bMultiplayer && !CoopCombat::Active())\n")
        # A client's exchange drop reaches the server a round trip later; leave the old
        # weapon before the reach holsters the hand (CoopCombat::DropExchangeItem).
        coop_combat_replace(source
            "\t\t\tif(pPlayer->DropItem(pItem->GetEntityId(), 8.0f, true))\n\t\t\t\tdrop_success=true;\n"
            "\t\t\tif(CoopCombat::Active() && !IsServer())\n\t\t\t\tdrop_success=CoopCombat::DropExchangeItem(pPlayer, pItem);\n\t\t\telse if(pPlayer->DropItem(pItem->GetEntityId(), 8.0f, true))\n\t\t\t\tdrop_success=true;\n")
        # During the client's offhand item pickup reach (eOHS_PICKING_ITEM) and the
        # round-trip until ClPickUp arrives, IgnoreCollisions cannot protect the
        # player: PE_STATIC items cannot switch to rigid on a client, PE_RIGID items
        # lose their constraint when server physics arrives, and EndPickUpItem clears
        # the constraint before the server responds. Disable physics locally on the
        # client for the reach + RTT instead, restoring cleanly if aborted/rejected.
        coop_combat_replace(source
            "\t\telse if(m_currentState&(eOHS_PICKING|eOHS_HOLDING_OBJECT|eOHS_THROWING_OBJECT|eOHS_MELEE))\n\t\t{\n\t\t\tIgnoreCollisions(false,m_heldEntityId);\n\t\t\tDrawNear(false,m_heldEntityId);\n\t\t}\n"
            "\t\telse if(m_currentState&(eOHS_PICKING|eOHS_HOLDING_OBJECT|eOHS_THROWING_OBJECT|eOHS_MELEE))\n\t\t{\n\t\t\tIgnoreCollisions(false,m_heldEntityId);\n\t\t\tDrawNear(false,m_heldEntityId);\n\t\t}\n\t\telse if(CoopCombat::Active() && !IsServer() && m_currentState==eOHS_PICKING_ITEM)\n\t\t{\n\t\t\tDrawNear(false,m_heldEntityId);\n\t\t\tCoopCombat::CancelItemPickup(m_heldEntityId);\n\t\t}\n")
        coop_combat_replace(source
            "\t\tif((pPE && m_constraintId && m_checkForConstraintDelay<0) ||\n\t\t\t (pPE && !m_constraintId && pPE->GetType()==PE_ARTICULATED))\n"
            "\t\tif(CoopCombat::Active() && !IsServer() && m_currentState==eOHS_PICKING_ITEM)\n\t\t{\n\t\t\tIItem* pHeldItem = m_pItemSystem->GetItem(m_heldEntityId);\n\t\t\tif ((pHeldItem && pHeldItem->GetOwnerId()) || pEntity->IsHidden())\n\t\t\t\treturn;\n\t\t}\n\t\tif(!(CoopCombat::Active() && m_currentState==eOHS_PICKING_ITEM) &&\n\t\t\t((pPE && m_constraintId && m_checkForConstraintDelay<0) ||\n\t\t\t (pPE && !m_constraintId && pPE->GetType()==PE_ARTICULATED)))\n")
        coop_combat_replace(source
            "\t\t//This is need it for breakable/joint-constraints stuff\n\t\tif(IPhysicalEntity* pPhys = pEntity->GetPhysics())\n"
            "\t\t//This is need it for breakable/joint-constraints stuff\n\t\tif(CoopCombat::Active() && !IsServer() && m_currentState==eOHS_PICKING_ITEM)\n\t\t\tCoopCombat::KeepItemPickupDisabled(pEntity, false);\n\t\telse if(IPhysicalEntity* pPhys = pEntity->GetPhysics())\n")
        coop_combat_replace(source
            "\t\tIgnoreCollisions(true,m_heldEntityId);\n\t\tDrawNear(true);\n"
            "\t\tif(CoopCombat::Active() && !IsServer() && m_currentState==eOHS_PICKING_ITEM)\n\t\t\tCoopCombat::BeginItemPickup(pEntity);\n\t\telse\n\t\t\tIgnoreCollisions(true,m_heldEntityId);\n\t\tDrawNear(true);\n")
        coop_combat_replace(source
            "\tGetOwnerActor()->PickUpItem(m_heldEntityId, true);\n\tIgnoreCollisions(false,m_heldEntityId);\n"
            "\tGetOwnerActor()->PickUpItem(m_heldEntityId, true);\n\tif(CoopCombat::Active() && !IsServer())\n\t{\n\t\tDrawNear(false,m_heldEntityId);\n\t\tCoopCombat::FinishItemPickup(m_pEntitySystem->GetEntity(m_heldEntityId));\n\t}\n\telse\n\t\tIgnoreCollisions(false,m_heldEntityId);\n")
    elseif(unit STREQUAL "VehicleWeapon")
        # The friendly check runs on every peer for every player-held vehicle weapon.
        # As in the campaign, only the gunner's own client checks its aim: another
        # client stopped the gunner's machine gun there (loop cut, tail sound, silent
        # tracers) whenever the gunner's aim, as it saw it, crossed a friendly.
        coop_combat_replace(source
            "\tif(pOwner && pOwner->IsPlayer() && gEnv->bMultiplayer)\n"
            "\tif(pOwner && pOwner->IsPlayer() && gEnv->bMultiplayer && (!CoopCombat::Active() || pOwner->IsClient()))\n")
        coop_combat_replace(source
            "\t\t\tbool bFriendly = SAFE_HUD_FUNC_RET(GetCrosshair()->IsFriendlyEntity(pLookAtEntity));"
            "\t\t\tbool bFriendly = SAFE_HUD_FUNC_RET(GetCrosshair()->IsFriendlyEntity(pLookAtEntity));\n\t\t\tif (CoopCombat::Active())\n\t\t\t{\n\t\t\t\tLowerWeapon(bFriendly);\n\t\t\t\tif (bFriendly) StopFire();\n\t\t\t}")
    elseif(unit STREQUAL "GameRulesClientServer")
        # Skip protected actors before applying physical pressure, then filter
        # the Lua hit list as well. Explosions bypass ProcessServerHit entirely.
        coop_combat_replace(source
            "\t\tgEnv->pPhysicalWorld->SimulateExplosion( &explosion, 0, 0, ent_living);"
            "\t\tstd::vector<IPhysicalEntity*> coopSkips;\n\t\tCoopCombat::ExplosionSkips(explosionInfo, coopSkips);\n\t\tgEnv->pPhysicalWorld->SimulateExplosion(&explosion, coopSkips.empty() ? nullptr : &coopSkips[0], static_cast<int>(coopSkips.size()), ent_living);")
        coop_combat_replace(source
            "\t\tCommitAffectedEntitiesSet(m_scriptExplosionInfo, affectedEntities);"
            "\t\tCoopCombat::FilterExplosion(explosionInfo, affectedEntities);\n\t\tCommitAffectedEntitiesSet(m_scriptExplosionInfo, affectedEntities);")
        # Multiplayer skips ExplosionEvent, leaving enemies unaware of grenades,
        # rockets, barrels and tank shells detonating nearby.
        coop_combat_replace(source
            "\tif (gEnv->pAISystem && !gEnv->bMultiplayer)\n\t{\n\t\tIAIObject\t*pShooterAI(pShooter!=NULL ? pShooter->GetAI() : NULL);\n\t\tgEnv->pAISystem->ExplosionEvent(explosionInfo.pos,explosionInfo.radius, pShooterAI);\n\t}"
            "\tif (gEnv->pAISystem && (!gEnv->bMultiplayer || (gEnv->bServer && CoopCombat::Active())))\n\t{\n\t\tif (gEnv->bServer && CoopCombat::Active())\n\t\t\tCoopCombat::OnServerExplosion(explosionInfo.shooterId, explosionInfo.pos, explosionInfo.radius);\n\t\tIAIObject\t*pShooterAI(pShooter!=NULL ? pShooter->GetAI() : NULL);\n\t\tgEnv->pAISystem->ExplosionEvent(explosionInfo.pos,explosionInfo.radius, pShooterAI);\n\t}")
        # CNanoSuit::Hit runs player_damage_armormode only when the struck player is the
        # local client; replay it on the client when ClDamageIndicator arrives.
        coop_combat_replace(source
            "\tSAFE_HUD_FUNC(IndicateDamage(params.weaponId, dir, vehicle));\n\tSAFE_HUD_FUNC(ShowTargettingAI(params.shooterId));\n\treturn true;"
            "\tSAFE_HUD_FUNC(IndicateDamage(params.weaponId, dir, vehicle));\n\tSAFE_HUD_FUNC(ShowTargettingAI(params.shooterId));\n\tCoopCombat::OnClientDamageIndicator(params.shooterId, params.weaponId);\n\treturn true;")
    elseif(unit STREQUAL "AmmoPickup")
        # Picking up incendiary rounds gives the FY71 incendiary magazine in single
        # player only; without the accessory the weapon menu offers no ammo choice.
        # The remainder is set through the weapon so the owner's client learns it.
        coop_combat_replace(source
            "\tif(incendiary && !gEnv->bMultiplayer)\n"
            "\tif(incendiary && (!gEnv->bMultiplayer || CoopCombat::Active()))\n")
        coop_combat_replace(source
            "\t\t\t\tpInventory->SetAmmoCount(pClass,amount);\n"
            "\t\t\t\tif (CoopCombat::Active()) SetInventoryAmmoCount(pClass, amount); else pInventory->SetAmmoCount(pClass,amount);\n")
    elseif(unit STREQUAL "Rocket")
        # The headless server's Hunter (no clips) keeps its collision skeleton in one
        # pose far from the model players see; the shooter's client reports where its
        # copy of the rocket struck the drawn one (CCoopRules::SvRocketImpact).
        coop_combat_replace(source
            "	CProjectile::HandleEvent(event);

	if (!gEnv->bServer || IsDemoPlayback())"
            "	CProjectile::HandleEvent(event);

	CoopCombat::RocketCollision(*this, event);

	if (!gEnv->bServer || IsDemoPlayback())")
    elseif(unit STREQUAL "FreezingBeam")
        # Multiplayer applies a freezing beam's frost only on its owner's own client,
        # which an NPC (a Hunter, a MOAR Trooper or Scout) or a turret (the Warrior's
        # freeze beam) never is: their beams froze nobody. The server, which runs
        # their weapons, applies those beams' frost, as the campaign does.
        coop_combat_replace(source
            "  if (gEnv->bMultiplayer)  
	  if (CActor *pActor=m_pWeapon->GetOwnerActor())
		  if (pActor && !pActor->IsClient())
			  return;
"
            "  if (gEnv->bMultiplayer)
  {
	CActor *pActor=m_pWeapon->GetOwnerActor();
	if (CoopCombat::Active() && !(pActor && pActor->IsPlayer()))
	{
		if (!gEnv->bServer)
			return;
	}
	else if (pActor && !pActor->IsClient())
		return;
  }
")
    endif()
    set(output "${CMAKE_BINARY_DIR}/generated/${unit}.cpp")
    get_filename_component(directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    set(previous "")
    if(EXISTS "${output}")
        file(READ "${output}" previous)
    endif()
    if(NOT previous STREQUAL source)
        file(WRITE "${output}" "${source}")
    endif()
endforeach()
