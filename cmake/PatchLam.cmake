# Weapon flashlights (LAM, LAMFlashLight, LAMRifleFlashLight) in co-op.
# CLam::AttachLAMLight makes every multiplayer light whose owner is not the local
# player a DLF_FAKE light: only its flare and beam drew, nothing was lit by
# teammates' or NPCs' flashlights. Every flashlight now lights the world.
#
# A teammate's light, seen from outside, is exactly the light its owner sees:
# the first-person values (12 m, x5, shadows, no volumetric beam) at their full
# radius. The third-person beam material scales with the light's colour and
# draws the shadow map inside its volume, so it would fog the screen with dark
# holes. The light starts half a metre ahead of the lamp: a third-person weapon
# and the hands holding it cast shadows, which drew black discs in the middle of
# the cone. NPCs' lights keep their single-player third-person values.
function(coop_lam_replace variable old new)
    string(FIND "${${variable}}" "${old}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned Lam patch no longer matches: ${old}")
    endif()
    string(REPLACE "${old}" "${new}" patched "${${variable}}")
    set(${variable} "${patched}" PARENT_SCOPE)
endfunction()

file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/Lam.cpp" coop_lam_source)
string(REPLACE "\r\n" "\n" coop_lam_source "${coop_lam_source}")

coop_lam_replace(coop_lam_source
    "\t\tVec3 color = m_lamparams.light_color[id] * m_lamparams.light_diffuse_mul[id];\n    float specular = 1.0f/m_lamparams.light_diffuse_mul[id];\n"
    "\t\t// Co-op: a player's light seen from outside is the light its owner sees.\n\t\tCActor *pCoopOwner = pLightAttach->GetOwnerActor();\n\t\tconst int src = (id == 1 && pCoopOwner && pCoopOwner->IsPlayer() && m_lamparams.light_range[0] > 0.f) ? 0 : id;\n\t\tVec3 color = m_lamparams.light_color[src] * m_lamparams.light_diffuse_mul[src];\n    float specular = 1.0f/m_lamparams.light_diffuse_mul[src];\n")

coop_lam_replace(coop_lam_source
    "\t\t\tif(gEnv->bMultiplayer)\n\t\t\t{\n\t\t\t\tif(!pOwner->IsClient())\n\t\t\t\t\tfakeLight = true;\n\t\t\t\telse\n\t\t\t\t\tcastShadows = true;\n\t\t\t}\n\t\t\telse\n\t\t\t{\n\t\t\t\tif(pOwner->IsPlayer())\n\t\t\t\t\tcastShadows = true;\n\t\t\t\t//castShadows = false; //Not for now\n\t\t\t}\n"
    "\t\t\t// Co-op: multiplayer faked every light but the local player's; all now light the world.\n\t\t\tif(pOwner->IsPlayer())\n\t\t\t\tcastShadows = true;\n")

coop_lam_replace(coop_lam_source
    "\t\t\t\tif(IEntityRenderProxy* pRenderProxy = static_cast<IEntityRenderProxy*>(pOwner->GetEntity()->GetProxy(ENTITY_PROXY_RENDER)))\n"
    "\t\t\t\t// Co-op: a third-person light skips the weapon it sits on.\n\t\t\t\tif(IEntityRenderProxy* pRenderProxy = static_cast<IEntityRenderProxy*>((id == 1 ? pLightAttach->GetEntity() : pOwner->GetEntity())->GetProxy(ENTITY_PROXY_RENDER)))\n")

coop_lam_replace(coop_lam_source
    "m_lamparams.light_range[id], color, specular, m_lamparams.light_texture[id], m_lamparams.light_fov[id], helper.c_str(), localOffset, dir, m_lamparams.light_material[id].c_str(), m_lamparams.light_hdr_dyn[id]);"
    "m_lamparams.light_range[src], color, specular, m_lamparams.light_texture[src], m_lamparams.light_fov[src], helper.c_str(), src != id ? localOffset + dir * 0.5f : localOffset, dir, m_lamparams.light_material[src].c_str(), m_lamparams.light_hdr_dyn[src]);")

coop_lam_replace(coop_lam_source
    "\t\tif (m_lightID[eIGS_ThirdPerson] && m_smoothLaserLength > 0.0f)\n"
    "\t\t// Co-op: a player's light keeps its full first-person radius.\n\t\tif (m_lightID[eIGS_ThirdPerson] && m_smoothLaserLength > 0.0f && !(pActor && pActor->IsPlayer() && m_lamparams.light_range[eIGS_FirstPerson] > 0.f))\n")

set(COOP_LAM "${CMAKE_BINARY_DIR}/generated/Lam.cpp")
set(coop_lam_previous "")
if(EXISTS "${COOP_LAM}")
    file(READ "${COOP_LAM}" coop_lam_previous)
endif()
if(NOT coop_lam_previous STREQUAL coop_lam_source)
    file(WRITE "${COOP_LAM}" "${coop_lam_source}")
endif()
