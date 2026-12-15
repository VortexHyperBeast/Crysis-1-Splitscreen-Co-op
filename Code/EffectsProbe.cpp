#include "StdAfx.h"
#include "EffectsProbe.h"
#include <IConsole.h>
#include <ICmdLine.h>
#include <IEntitySystem.h>
#include <I3DEngine.h>
#include <IScriptSystem.h>
#include <cstdio>
#include <vector>

namespace
{
// coop_effects <tag>: writes every console variable and the state of the level's
// effect entities, so a co-op client can be compared with the original single player.
void DumpEffects(IConsoleCmdArgs* args)
{
    const char* tag = args->GetArgCount() > 1 ? args->GetArg(1) : "dump";
    const ICmdLineArg* capture = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_menucapture");
    string path;
    path.Format("%s\\effects-%s.txt", capture ? capture->GetValue() : ".", tag);
    FILE* file = fopen(path.c_str(), "w");
    if (!file)
    {
        CryLogAlways("[CrysisCoop] EFFECTS dump failed file=%s", path.c_str());
        return;
    }
    fprintf(file, "server=%d client=%d multiplayer=%d\n", gEnv->bServer ? 1 : 0, gEnv->bClient ? 1 : 0, gEnv->bMultiplayer ? 1 : 0);
    const size_t count = gEnv->pConsole->GetSortedVars(nullptr, 0);
    std::vector<const char*> names(count);
    gEnv->pConsole->GetSortedVars(names.data(), count);
    for (const char* name : names)
        if (ICVar* var = gEnv->pConsole->GetCVar(name))
            fprintf(file, "cvar %s=%s\n", name, var->GetString());
    // Post effects, the time of day's values and the engine's global lighting:
    // engine state that outlives a level and is not a console variable.
    static const char* const postEffects[] = { "VolumetricScattering_Amount", "VolumetricScattering_Tilling", "VolumetricScattering_Speed",
        "VolumetricScattering_Type", "VolumetricScattering_Quality", "ColorCorrection_Active", "Global_User_Brightness",
        "Global_User_Saturation", "Global_User_Contrast", "Global_User_ColorC", "Global_User_ColorM", "Global_User_ColorY",
        "Global_User_ColorK", "Global_User_ColorHue", "Global_Brightness", "Global_Saturation", "Global_Contrast", "Dof_User_Active",
        "Dof_Active", "ChromaShift_User_Amount", "ScreenFrost_Amount", "FilterBlurring_Amount", "SunShafts_Active", "SunShafts_Amount",
        "AlienInterference_Amount" };
    for (const char* name : postEffects)
    {
        float value = -999.0f;
        gEnv->p3DEngine->GetPostEffectParam(name, value);
        fprintf(file, "posteffect %s=%.4f\n", name, value);
    }
    for (int param = E3DPARAM_HDR_DYNAMIC_POWER_FACTOR; param <= E3DPARAM_COLORGRADING_FILTERS_GRAIN; ++param)
    {
        Vec3 value(0, 0, 0);
        gEnv->p3DEngine->GetGlobalParameter(E3DEngineParameter(param), value);
        fprintf(file, "global %d=%.4f,%.4f,%.4f\n", param, value.x, value.y, value.z);
    }
    if (ITimeOfDay* time = gEnv->p3DEngine->GetTimeOfDay())
        for (int i = 0; i < time->GetVariableCount(); ++i)
        {
            ITimeOfDay::SVariableInfo info;
            if (time->GetVariableInfo(i, info))
                fprintf(file, "tod %s=%.4f,%.4f,%.4f\n", info.name, info.fValue[0], info.fValue[1], info.fValue[2]);
        }
    const Vec3 sun = gEnv->p3DEngine->GetSunDir();
    const Vec3 sunColor = gEnv->p3DEngine->GetSunColor();
    const Vec3 skyColor = gEnv->p3DEngine->GetSkyColor();
    fprintf(file, "engine sun=%.3f,%.3f,%.3f suncolor=%.3f,%.3f,%.3f skycolor=%.3f,%.3f,%.3f\n", sun.x, sun.y, sun.z,
        sunColor.x, sunColor.y, sunColor.z, skyColor.x, skyColor.y, skyColor.z);
    int lights = 0, lightsHidden = 0, lightsLit = 0, particles = 0, particlesHidden = 0, particlesAlive = 0;
    IEntityItPtr it = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = it->Next())
    {
        const char* cls = entity->GetClass()->GetName();
        if (!stricmp(cls, "Light"))
        {
            ++lights;
            lightsHidden += entity->IsHidden() ? 1 : 0;
            SEntitySlotInfo info;
            lightsLit += entity->GetSlotInfo(1, info) && info.pLight ? 1 : 0;
            continue;
        }
        if (!stricmp(cls, "Lightning"))
        {
            float intensity = -1.0f;
            int striking = -1, stop = -1, active = -1;
            if (IScriptTable* script = entity->GetScriptTable())
            {
                script->GetValue("light_intensity", intensity);
                script->GetValue("bStriking", striking);
                script->GetValue("bStopStrike", stop);
                script->GetValue("bActive", active);
            }
            CryLogAlways("[CrysisCoop] EFFECTS lightning %s hidden=%d updating=%d slots=%d intensity=%.3f striking=%d stop=%d active=%d "
                "gameobject=%d policy=%d flags=%x",
                entity->GetName(), entity->IsHidden() ? 1 : 0, entity->IsActive() ? 1 : 0, entity->GetSlotCount(), intensity, striking, stop, active,
                entity->GetProxy(ENTITY_PROXY_USER) ? 1 : 0, int(entity->GetUpdatePolicy()), entity->GetFlags());
            continue;
        }
        const bool particle = !stricmp(cls, "ParticleEffect");
        if (particle) { ++particles; particlesHidden += entity->IsHidden() ? 1 : 0; }
        if (!particle && stricmp(cls, "Tornado") && stricmp(entity->GetName(), "Sphere")) continue;
        bool alive = false;
        string slots;
        for (int slot = 0; slot < entity->GetSlotCount(); ++slot)
        {
            if (!entity->IsSlotValid(slot)) continue;
            IParticleEmitter* emitter = entity->GetParticleEmitter(slot);
            alive |= emitter && emitter->IsAlive();
            AABB box(AABB::RESET);
            if (emitter) box = emitter->GetBBox();
            slots += string().Format(" %d:%s%x/%.0f", slot, emitter ? (emitter->IsAlive() ? "E+" : "E-") : "S", entity->GetSlotFlags(slot),
                emitter && !box.IsReset() ? box.GetSize().GetLength() : 0.0f);
        }
        particlesAlive += particle && alive ? 1 : 0;
        if (particle) continue;
        const Vec3 pos = entity->GetWorldPos();
        const Vec3 scale = entity->GetScale();
        fprintf(file, "entity %s class=%s hidden=%d invisible=%d flags=%x pos=%.1f,%.1f,%.1f scale=%.3f slots=%d%s\n", entity->GetName(), cls,
            entity->IsHidden() ? 1 : 0, entity->IsInvisible() ? 1 : 0, entity->GetFlags(), pos.x, pos.y, pos.z, scale.x,
            entity->GetSlotCount(), slots.c_str());
    }
    fprintf(file, "lights total=%d hidden=%d lit=%d\nparticles total=%d hidden=%d alive=%d\n", lights, lightsHidden, lightsLit,
        particles, particlesHidden, particlesAlive);
    fclose(file);
    CryLogAlways("[CrysisCoop] EFFECTS dump file=%s cvars=%u lights=%d/%d particles=%d/%d", path.c_str(), unsigned(count), lightsLit, lights,
        particlesAlive, particles);
}

}

void RegisterEffectsProbe()
{
    gEnv->pConsole->AddCommand("coop_effects", &DumpEffects, VF_RESTRICTEDMODE, "Write console variables and effect entity state.");
}
