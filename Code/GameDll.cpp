#include "StdAfx.h"
#include "CoopGame.h"
#include "BuildInfo.h"
#include "SplitScreen.h"

#include <CryLibrary.h>
#include <platform_impl.h>
#include <windows.h>
#include <cstring>
#include <new>

namespace
{
// CrySystem sleeps 100 ms up to ten times a frame while its window is in the
// background, unless the game is already multiplayer (CSystem::SleepIfInactive
// in 1.2.1). The co-op menu, lobby and loading run before that, so a client in
// the background stalls its team. Multiplayer never sleeps; neither does co-op.
void KeepRunningInBackground()
{
    static const unsigned char Prologue[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x60, 0x80, 0xB9, 0xFB, 0x05, 0x00, 0x00, 0x00};
    if (gEnv->pSystem->IsDedicated())
        return; // A server has no window and never sleeps.
    HMODULE system = GetModuleHandleA("CrySystem.dll");
    unsigned char* sleep = system ? reinterpret_cast<unsigned char*>(system) + 0x35CF0 : nullptr;
    DWORD protection = 0;
    if (!sleep || std::memcmp(sleep, Prologue, sizeof(Prologue)) != 0 ||
        !VirtualProtect(sleep, 1, PAGE_EXECUTE_READWRITE, &protection))
    {
        CryLogAlways("[CrysisCoop] Background sleep unchanged: unexpected CrySystem.dll");
        return;
    }
    *sleep = 0xC3; // ret
    VirtualProtect(sleep, 1, protection, &protection);
    FlushInstructionCache(GetCurrentProcess(), sleep, 1);
    CryLogAlways("[CrysisCoop] Background sleep disabled");
}

// CrySoundSystem pauses its device when the window loses focus and, on focus
// back, starts every sound requested meanwhile at once (its CHANGE_FOCUS
// handler in 1.2.1). The game runs on in the background, so the scenes' music
// and lines piled up. The window goes silent instead and its sounds keep time.
using SystemEventFn = void (*)(ISystemEventListener*, ESystemEvent, UINT_PTR, UINT_PTR);
SystemEventFn g_soundSystemEvent = nullptr;
bool g_mutedInBackground = false;

void SoundSystemEvent(ISystemEventListener* listener, ESystemEvent event, UINT_PTR wparam, UINT_PTR lparam)
{
    if (event == ESYSTEM_EVENT_CHANGE_FOCUS && gEnv->pSoundSystem && (wparam == 0) != g_mutedInBackground)
    {
        g_mutedInBackground = wparam == 0;
        gEnv->pSoundSystem->Mute(g_mutedInBackground); // counted; ours stays balanced
        CryLogAlways("[CrysisCoop] Sound %s with window focus", g_mutedInBackground ? "muted" : "unmuted");
    }
    // Focus back still goes through: it resumes a device paused before the hook.
    if (event != ESYSTEM_EVENT_CHANGE_FOCUS || wparam != 0) g_soundSystemEvent(listener, event, wparam, lparam);
}

void MuteSoundInBackground()
{
    // CSoundSystem's ISystemEventListener base and its OnSystemEvent in 1.2.1.
    const size_t ListenerOffset = 0xF0, HandlerRva = 0x3D470;
    if (gEnv->pSystem->IsDedicated() || !gEnv->pSoundSystem) return;
    HMODULE sound = GetModuleHandleA("CrySoundSystem.dll");
    auto* listener = reinterpret_cast<ISystemEventListener*>(reinterpret_cast<char*>(gEnv->pSoundSystem) + ListenerOffset);
    MEMORY_BASIC_INFORMATION memory = {};
    void** table = nullptr;
    DWORD protection = 0;
    const bool valid = sound && VirtualQuery(gEnv->pSoundSystem, &memory, sizeof(memory)) && memory.State == MEM_COMMIT &&
        (table = *reinterpret_cast<void***>(listener)) != nullptr &&
        VirtualQuery(table, &memory, sizeof(memory)) && memory.AllocationBase == sound &&
        table[0] == reinterpret_cast<char*>(sound) + HandlerRva;
    if (!valid || !VirtualProtect(&table[0], sizeof(void*), PAGE_READWRITE, &protection))
    {
        CryLogAlways("[CrysisCoop] Background sound unchanged: unexpected CrySoundSystem.dll");
        return;
    }
    g_soundSystemEvent = reinterpret_cast<SystemEventFn>(table[0]);
    table[0] = reinterpret_cast<void*>(&SoundSystemEvent);
    VirtualProtect(&table[0], sizeof(void*), protection, &protection);
    CryLogAlways("[CrysisCoop] Background sound muted instead of paused");
}

// CryPhysics 1.2.1 has two bugs that combine into a physics-thread crash when a
// ragdoll steps with dt < 1 ms (e.g. an NPC dying while a client loads over a
// delayed link):
// 1. ae_joint::ae_joint (+0x4450) leaves rotaxes[3], quat and other fields
//    uninitialized; CArticulatedEntity::Step returns early on dt < 1 ms before
//    CalcRotAxes runs, and RegisterContacts then reads heap garbage from
//    rotaxes and turns joint velocity and bbox into NaN.
// 2. CPhysicalWorld::GetEntitiesInBox (+0x777A8) checks its query cache with
//    ucomiss + jne without testing parity (jp), so a NaN bbox hits a stale
//    CheckAreas entry, returns a CPhysArea* as a CPhysicalEntity* and corrupts
//    it in ScheduleForStep (later faulting at +0x4FA7A or +0x858A7).
using JointCtorFn = void* (*)(void*);
JointCtorFn g_origJointCtor = nullptr;

void* InitArticulatedJoint(void* joint)
{
    std::memset(joint, 0, 0x4F0);
    void* result = g_origJointCtor(joint);
    auto* fields = reinterpret_cast<float*>(joint);
    fields[0x60 / 4] = 1.0f;      // quat.w = 1
    fields[0x498 / 4 + 0] = 1.0f; // rotaxes[0] = (1, 0, 0)
    fields[0x498 / 4 + 4] = 1.0f; // rotaxes[1] = (0, 1, 0)
    fields[0x498 / 4 + 8] = 1.0f; // rotaxes[2] = (0, 0, 1)
    return result;
}

void FixCryPhysics()
{
    static const unsigned char JointCtorPrologue[] = {
        0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0xD9, 0x48, 0x81, 0xC1,
        0x70, 0x03, 0x00, 0x00, 0xE8, 0xCB, 0x88, 0x08, 0x00,
    };
    static const unsigned char CacheCheckOrig[] = {
        0xF3, 0x0F, 0x2A, 0xC0, 0xF3, 0x0F, 0x58, 0xEB, 0xF3, 0x0F, 0x58, 0xE8, 0xF3,
        0x41, 0x0F, 0x2A, 0xC0, 0xF3, 0x0F, 0x58, 0xE9, 0xF3, 0x0F, 0x58, 0xEA, 0xF3,
        0x0F, 0x58, 0xEC, 0xF3, 0x0F, 0x58, 0xE8, 0x41, 0x0F, 0x2E, 0xE9, 0x75, 0x78,
    };
    static const unsigned char CacheCheckFixed[] = {
        0xF3, 0x0F, 0x58, 0xEB,             // addss xmm5, xmm3
        0xF3, 0x0F, 0x58, 0xE9,             // addss xmm5, xmm1
        0xF3, 0x0F, 0x58, 0xEA,             // addss xmm5, xmm2
        0xF3, 0x0F, 0x58, 0xEC,             // addss xmm5, xmm4
        0x44, 0x09, 0xC0,                   // or eax, r8d
        0x0F, 0x85, 0x86, 0x00, 0x00, 0x00, // jne +0x77826
        0x41, 0x0F, 0x2E, 0xE9,             // ucomiss xmm5, xmm9
        0x0F, 0x85, 0x7C, 0x00, 0x00, 0x00, // jne +0x77826
        0x7A, 0x7A,                         // jp  +0x77826
        0x66, 0x90,                         // nop
    };
    static_assert(sizeof(CacheCheckOrig) == sizeof(CacheCheckFixed), "CacheCheck patch size mismatch");

    HMODULE physics = GetModuleHandleA("CryPhysics.dll");
    if (!physics)
    {
        CryLogAlways("[CrysisCoop] CryPhysics fixes skipped: CryPhysics.dll not loaded");
        return;
    }
    auto* base = reinterpret_cast<unsigned char*>(physics);
    unsigned char* jointCtor = base + 0x4450;
    unsigned char* cacheCheck = base + 0x77787;
    bool fixedJoint = false;
    bool fixedCache = false;

    if (std::memcmp(jointCtor, JointCtorPrologue, sizeof(JointCtorPrologue)) == 0)
    {
        auto* trampoline = static_cast<unsigned char*>(
            VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        DWORD protection = 0;
        if (trampoline && VirtualProtect(jointCtor, sizeof(JointCtorPrologue), PAGE_EXECUTE_READWRITE, &protection))
        {
            unsigned char* rigidBodyCtor = base + 0x8CD30;
            unsigned char* jointResume = base + 0x4465;
            size_t pos = 0;
            std::memcpy(trampoline + pos, JointCtorPrologue, 16); // push rbx .. add rcx, 0x370
            pos += 16;
            trampoline[pos++] = 0x48;
            trampoline[pos++] = 0xB8;
            std::memcpy(trampoline + pos, &rigidBodyCtor, sizeof(rigidBodyCtor));
            pos += sizeof(rigidBodyCtor);
            trampoline[pos++] = 0xFF;
            trampoline[pos++] = 0xD0; // call rax (RigidBody::RigidBody)
            trampoline[pos++] = 0x48;
            trampoline[pos++] = 0xB8;
            std::memcpy(trampoline + pos, &jointResume, sizeof(jointResume));
            pos += sizeof(jointResume);
            trampoline[pos++] = 0xFF;
            trampoline[pos++] = 0xE0; // jmp rax (ae_joint::ae_joint + 0x15)
            DWORD trampProt = 0;
            VirtualProtect(trampoline, 64, PAGE_EXECUTE_READ, &trampProt);
            FlushInstructionCache(GetCurrentProcess(), trampoline, pos);
            g_origJointCtor = reinterpret_cast<JointCtorFn>(trampoline);

            void* hookAddr = reinterpret_cast<void*>(&InitArticulatedJoint);
            unsigned char detour[sizeof(JointCtorPrologue)];
            std::memset(detour, 0x90, sizeof(detour));
            detour[0] = 0xFF;
            detour[1] = 0x25;
            detour[2] = 0x00;
            detour[3] = 0x00;
            detour[4] = 0x00;
            detour[5] = 0x00;
            std::memcpy(detour + 6, &hookAddr, sizeof(hookAddr));
            std::memcpy(jointCtor, detour, sizeof(detour));
            VirtualProtect(jointCtor, sizeof(JointCtorPrologue), protection, &protection);
            FlushInstructionCache(GetCurrentProcess(), jointCtor, sizeof(JointCtorPrologue));
            fixedJoint = true;
        }
        else if (trampoline)
        {
            VirtualFree(trampoline, 0, MEM_RELEASE);
        }
    }

    if (std::memcmp(cacheCheck, CacheCheckOrig, sizeof(CacheCheckOrig)) == 0)
    {
        DWORD protection = 0;
        if (VirtualProtect(cacheCheck, sizeof(CacheCheckFixed), PAGE_EXECUTE_READWRITE, &protection))
        {
            std::memcpy(cacheCheck, CacheCheckFixed, sizeof(CacheCheckFixed));
            VirtualProtect(cacheCheck, sizeof(CacheCheckFixed), protection, &protection);
            FlushInstructionCache(GetCurrentProcess(), cacheCheck, sizeof(CacheCheckFixed));
            fixedCache = true;
        }
    }

    if (fixedJoint && fixedCache)
        CryLogAlways("[CrysisCoop] CryPhysics fixes applied (ae_joint init, GetEntitiesInBox NaN check)");
    else
        CryLogAlways("[CrysisCoop] CryPhysics fixes partial/skipped: joint=%d cache=%d", fixedJoint ? 1 : 0, fixedCache ? 1 : 0);
}
}

extern "C" GAME_API const char* GetUserDirName()
{
    return "CrysisCoop";
}

extern "C" GAME_API IGame* CreateGame(IGameFramework* framework)
{
    ModuleInitISystem(framework->GetISystem());
    CryLogAlways("[CrysisCoop] CreateGame version=%s arch=x64 sdk=%s", COOP_VERSION, COOP_SDK_COMMIT);
    KeepRunningInBackground();
    MuteSoundInBackground();
    FixCryPhysics();
    SplitScreen::Init();
    alignas(CCoopGame) static unsigned char gameStorage[sizeof(CCoopGame)];
    return new (gameStorage) CCoopGame();
}
