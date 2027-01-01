#include "StdAfx.h"
#include "SplitScreen.h"
#include "SplitTest.h"
#include "SplitCost.h"
#include "EffectsProbe.h"
#include "TerrainSprites.h"
#include "CoopMaster.h"
#include "CoopNat.h"
#include "CoopSpawnTemplates.h"
#include "CoopGame.h"
#include "BuildInfo.h"
#include "GameCVars.h"
#include "ILevelSystem.h"
#include "CoopCombat.h"
#include "Menus/FlashMenuObject.h"
#include "Menus/FlashMenuScreen.h"

#include <ScriptHelpers.h>
#include <windows.h>
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <string>

namespace
{
struct DifficultySink : ILoadConfigurationEntrySink
{
    void OnLoadConfigurationEntry(const char* key, const char* value, const char*) override
    {
        if (ICVar* var = gEnv->pConsole->GetCVar(key))
            var->ForceSet(value);
    }
};

// The host's choice (-coop_difficulty 1..4), else the game's own default, Normal.
int CoopDifficulty()
{
    const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_difficulty");
    const int level = arg ? arg->GetIValue() : 0;
    return level >= 1 && level <= 4 ? level : 2;
}

// Only the server runs AI, and it has no menu to load this; it loads the same
// file as CFlashMenuObject::LoadDifficultyConfig. Scripted AI tests keep the
// engine defaults so their players survive the fixed combat steps.
void ApplyDifficulty()
{
    static const char* const files[] = { "", "config/diff_easy.cfg", "config/diff_normal.cfg", "config/diff_hard.cfg", "config/diff_bauer.cfg" };
    const int difficulty = CoopDifficulty();
    if (!gEnv->bServer || g_pGameCVars->g_difficultyLevel == difficulty ||
        gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_defaultdifficulty"))
        return;
    DifficultySink sink;
    gEnv->pSystem->LoadConfiguration(files[difficulty], &sink);
    ICVar* alive =gEnv->pConsole->GetCVar("ai_RODAliveTime");
    CryLogAlways("[CrysisCoop] Difficulty applied level=%d aliveTime=%s health=%d",
        g_pGameCVars->g_difficultyLevel, alive ? alive->GetString() : "", g_pGameCVars->g_playerHealthValue);
}

// The engine sends a joining client every console variable that the game's
// Scripts/Network/cvars.txt does not exempt, with the server's value. That list
// leaves out part of the machine-spec groups (r_GlowScreenMultiplier,
// r_ColorGrading, vegetation view distance, battle dust, splashes...), so every
// client got the headless server's raw defaults instead of its own spec: lights
// glowed through walls, colors and distances differed from the campaign. Every
// member of a sys_spec group is the player's own quality setting, as in single player.
void KeepSpecSettingsLocal()
{
    std::vector<const char*> groups(gEnv->pConsole->GetSortedVars(nullptr, 0, "sys_spec_"));
    groups.resize(gEnv->pConsole->GetSortedVars(groups.data(), groups.size(), "sys_spec_"));
    int marked = 0;
    for (const char* group : groups)
    {
        string path;
        path.Format("Config/CVarGroups/%s.cfg", group);
        FILE* file = gEnv->pCryPak->FOpen(path.c_str(), "rb");
        if (!file) continue;
        std::vector<char> buffer(gEnv->pCryPak->FGetSize(file) + 1);
        const size_t length = gEnv->pCryPak->FReadRaw(buffer.data(), 1, buffer.size() - 1, file);
        gEnv->pCryPak->FClose(file);
        const string text(buffer.data(), length);
        for (size_t start = 0; start < text.size();)
        {
            size_t end = text.find('\n', start);
            if (end == string::npos) end = text.size();
            const size_t equals = text.find('=', start);
            if (equals < end)
            {
                const string name = text.substr(start, equals - start).Trim();
                ICVar* var = name.empty() ? nullptr : gEnv->pConsole->GetCVar(name.c_str());
                if (var && !(var->GetFlags() & VF_NOT_NET_SYNCED))
                {
                    var->SetFlags(var->GetFlags() | VF_NOT_NET_SYNCED);
                    ++marked;
                }
            }
            start = end + 1;
        }
    }
    // The clock travels through the rules' synchronised values. The engine writes it into these variables as well,
    // in a chapter whose graph moves the sun (the mine) in every frame, and a variable on its way to a joining
    // client starts again when it changes: a guest further away than a frame or two never got past that step.
    for (const char* name : { "e_time_of_day", "e_time_of_day_speed" })
    {
        ICVar* var = gEnv->pConsole->GetCVar(name);
        CryLogAlways("[CrysisCoop] %s %s", name, !var ? "does not exist" : var->GetFlags() & VF_NOT_NET_SYNCED ? "was local already" : "kept local");
        if (var) var->SetFlags(var->GetFlags() | VF_NOT_NET_SYNCED);
    }
    CryLogAlways("[CrysisCoop] Spec settings kept local groups=%u cvars=%d", unsigned(groups.size()), marked);
}

// What a joining window gets told first, before anything else: every variable left over by the two lists above, one
// after the other. Over a slow line (170 ms, 3 % lost) coming back into a running game took about 100 s on test185 to
// test188, and the window stood still at exactly this step. Most of them hold the value the window has as well, from the
// same program and the same files. An online server tells only the others: whatever was changed here, whatever a level of
// difficulty sets, and from then on everything that changes. -split_tellall 1 is the old way, for comparing.
struct UntoldVars : IConsoleVarSink, ILoadConfigurationEntrySink
{
    std::set<string> names, settable;
    void OnLoadConfigurationEntry(const char* key, const char*, const char*) override { settable.insert(string(key).MakeLower()); }
    void Tell(ICVar* var)
    {
        if (!var) return;
        const auto found = names.find(string(var->GetName()).MakeLower());
        if (found == names.end()) return;
        names.erase(found);
        var->SetFlags(var->GetFlags() & ~VF_NOT_NET_SYNCED);
    }
    bool OnBeforeVarChange(ICVar* var, const char*) override { Tell(var); return true; }
    void OnAfterVarChange(ICVar* var) override { Tell(var); }
};
UntoldVars* g_untold = nullptr;

void TellOnlyWhatDiffers()
{
    ICmdLine* line = gEnv->pSystem->GetICmdLine();
    if (g_untold || !gEnv->pSystem->IsDedicated() || !line->FindArg(eCLAT_Pre, "split_online")) return;
    UntoldVars* untold = new UntoldVars;
    for (const char* file : { "config/diff_easy.cfg", "config/diff_normal.cfg", "config/diff_hard.cfg", "config/diff_bauer.cfg", "config/singleplayer.cfg", "config/multiplayer.cfg" })
        gEnv->pSystem->LoadConfiguration(file, untold);
    // These two the game's own code writes without the console noticing.
    for (const char* name : { "g_difficultylevel", "hud_enablealieninterference", "hud_alieninterferencestrength" }) untold->settable.insert(name);
    const bool all = line->FindArg(eCLAT_Pre, "split_tellall") != nullptr;
    std::vector<const char*> vars(gEnv->pConsole->GetSortedVars(nullptr, 0));
    vars.resize(gEnv->pConsole->GetSortedVars(vars.data(), vars.size()));
    std::map<string, int> untoldOf;
    string told;
    int toldCount = 0;
    for (const char* name : vars)
    {
        ICVar* var = gEnv->pConsole->GetCVar(name);
        if (!var || var->GetFlags() & VF_NOT_NET_SYNCED) continue;
        const string lower = string(name).MakeLower();
        if (all || var->GetFlags() & VF_MODIFIED || untold->settable.count(lower))
        {
            ++toldCount;
            if (told.length() < 1500) told += string(" ") + name;
            continue;
        }
        var->SetFlags(var->GetFlags() | VF_NOT_NET_SYNCED);
        untold->names.insert(lower);
        ++untoldOf[lower.substr(0, lower.find('_'))];
    }
    gEnv->pConsole->AddConsoleVarSink(untold);
    g_untold = untold;
    string groups;
    for (const auto& entry : untoldOf) groups += string().Format(" %s %d", entry.first.c_str(), entry.second);
    CryLogAlways("[CrysisCoop] VARS a joining window is told %d, not told %u (of %u):%s", toldCount, unsigned(untold->names.size()), unsigned(vars.size()), groups.c_str());
    if (SplitTest::Enabled()) CryLogAlways("[SplitTest] VARS told:%s", told.c_str());
}

void ApplyVehicleRules()
{
    // Easy/Normal enable the campaign's solo-driver turret control. Co-op
    // always requires a gunner, on the server and on every client. Difficulty
    // config loads (including the client's menu) must not enable it again.
    if (CoopCombat::Active())
        if (ICVar* remoteGun = gEnv->pConsole->GetCVar("v_driverControlledMountedGuns"))
            if (remoteGun->GetIVal() != 0) remoteGun->ForceSet("0");
    // Multiplayer.cfg puts out an empty vehicle's lights after 10 s; the campaign's
    // singleplayer.cfg keeps them on. The server's value reaches every client.
    if (CoopCombat::Active())
        if (ICVar* lights = gEnv->pConsole->GetCVar("v_lights_disable_time"))
            if (lights->GetFVal() != -1.0f) lights->ForceSet("-1");
}

// The co-op levels are built from the player's own Island files at the first
// start, see Code/Levels/CoopLevels.cpp. Returns whether it built anything.
bool PrepareLevels()
{
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&PrepareLevels), &module);
    wchar_t path[MAX_PATH * 4];
    GetModuleFileNameW(module, path, MAX_PATH * 4);
    std::wstring tool = path;
    tool = tool.substr(0, tool.rfind(L'\\')) + L"\\CrysisCoopLevels.exe";
    GetModuleFileNameW(nullptr, path, MAX_PATH * 4);
    std::wstring root = path;
    root = root.substr(0, root.rfind(L'\\'));
    root = root.substr(0, root.rfind(L'\\'));
    if (GetFileAttributesW(tool.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        CryLogAlways("[CrysisCoop] LEVELS generator missing");
        return false;
    }
    // A server has no one to show a window or ask for administrator rights.
    std::wstring command = L"\"" + tool + L"\" --auto --game \"" + root + L"\"";
    if (gEnv->pSystem->IsDedicated())
        command += L" --quiet";
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr, &startup, &process))
    {
        CryLogAlways("[CrysisCoop] LEVELS generator failed to start error=%lu", GetLastError());
        return false;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CryLogAlways("[CrysisCoop] LEVELS %s", code == 0 ? "up to date" : code == 3 ? "built" : "failed");
    return code == 3;
}

void PrintCoopStatus(IConsoleCmdArgs*)
{
    CryLogAlways("[CrysisCoop] Status version=%s arch=x64 dedicated=%d server=%d multiplayer=%d sdk=%s",
        COOP_VERSION, gEnv->pSystem->IsDedicated() ? 1 : 0,
        gEnv->bServer ? 1 : 0, gEnv->bMultiplayer ? 1 : 0, COOP_SDK_COMMIT);
}
}

bool CCoopGame::Init(IGameFramework* framework)
{
    CryLogAlways("[CrysisCoop] Init begin");
    // The server's file probe compares every client's Game/Scripts and game
    // binaries with its own and kicks it on any difference. Co-op is private
    // and the mod replaces scripts by design, so a client running a different
    // mod build was disconnected before it could join. Disable the probe on
    // every peer; the mod and map versions are still checked by the lobby.
    if (gEnv->pConsole)
        if (ICVar* cheat = gEnv->pConsole->GetCVar("sv_cheatprotection"))
        {
            const int previous = cheat->GetIVal();
            cheat->ForceSet("0");
            CryLogAlways("[CrysisCoop] Cheat protection disabled (was %d)", previous);
        }
    const bool levelsBuilt = PrepareLevels();
    if (!CGame::Init(framework))
    {
        CryLogAlways("[CrysisCoop] Init failed");
        return false;
    }
    if (levelsBuilt)
        framework->GetILevelSystem()->Rescan();
    KeepSpecSettingsLocal();

    // Co-op previously disabled player damage unconditionally. Preserve that
    // default, while honoring the game's existing server setting when supplied.
    if (!gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Post, "g_friendlyfireratio"))
        if (ICVar* friendlyFire = gEnv->pConsole->GetCVar("g_friendlyfireratio")) friendlyFire->Set(0.0f);

    m_smokeTest = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_smoketest") != nullptr;
    m_performanceProbe = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_perfprobe") != nullptr;
    m_performanceBlasts = m_performanceProbe && gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_perfblasts") != nullptr;
    m_performanceUnhide = m_performanceProbe && gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_perfunhide") != nullptr;
    m_networkProbe.Init();
    m_aiProbe.Init(*this);
    m_sceneSounds.Init(framework);
    RegisterTerrainSprites(framework);
    m_intro.Init(*this);
    m_itemConfiguration.Init(framework);
    m_menu.Init();
    m_splitMenu.Init(framework);
    SplitTest::Init();
    CCoopNat::Init();
    CCoopMaster::Init();
    RegisterEffectsProbe();
    gEnv->pConsole->AddCommand("coop_status", &PrintCoopStatus, VF_RESTRICTEDMODE, "Print CrysisCoop version and runtime mode.");
    CryLogAlways("[CrysisCoop] Init OK version=%s smoke=%d", COOP_VERSION, m_smokeTest ? 1 : 0);
    return true;
}

bool CCoopGame::CompleteInit()
{
    if (!CGame::CompleteInit())
        return false;

    CoopSpawnTemplates::Init();
    TellOnlyWhatDiffers();
    m_ready = true;
    CryLogAlways("[CrysisCoop] CompleteInit OK");
    return true;
}

int CCoopGame::Update(bool haveFocus, unsigned int updateFlags)
{
    {
        const SplitCost::Scope cost(SplitCost::P_Game);
        ApplyDifficulty();
        ApplyVehicleRules();
        m_intro.UpdateFlightPath();
        m_intro.UpdateCamera();
        SplitScreen::Update();
    }
    const int keepRunning = CGame::Update(haveFocus, updateFlags);
    const SplitCost::Scope cost(SplitCost::P_Game);
    if (keepRunning && m_performanceProbe) UpdatePerformance();
    if (keepRunning) m_intro.UpdateCamera();
    if (keepRunning && m_ready)
        m_menu.Update();
    if (keepRunning)
        m_splitMenu.Update();
    if (keepRunning && m_ready)
    {
        const float realDt = gEnv->pTimer ? gEnv->pTimer->GetRealFrameTime() : 0.016f;
        CCoopNat::Update(realDt);
        CCoopMaster::Update(realDt);
    }
    if (keepRunning && m_ready)
        m_intro.Update(*this);
    if (keepRunning && m_ready)
        m_aiProbe.Update(*this);
    if (keepRunning && m_ready)
        m_networkProbe.Update(*this);
    if (keepRunning && m_ready && m_smokeTest && ++m_smokeFrames == 30)
    {
        gEnv->pConsole->ExecuteString("coop_status");
        CryLogAlways("[CrysisCoop] SMOKE PASS version=%s frames=%u dedicated=%d",
            COOP_VERSION, m_smokeFrames, gEnv->pSystem->IsDedicated() ? 1 : 0);
        // Use the same exit path as the SDK's quit console command.
        CryLogAlways("[CrysisCoop] Smoke quit requested");
        gEnv->pSystem->Quit();
    }
    return keepRunning;
}

void CCoopGame::UpdatePerformance()
{
    auto* framework = GetIGameFramework();
    ILevel* level = framework->GetILevelSystem()->GetCurrentLevel();
    if (!level || !framework->IsGameStarted())
    {
        m_performanceLevel.clear();
        m_frameTimes.clear();
        m_performanceWarmup = 0;
        m_performanceElapsed = 0;
        m_performanceSlow = 0;
        return;
    }
    if (m_performanceLevel != level->GetLevelInfo()->GetName())
    {
        m_performanceLevel = level->GetLevelInfo()->GetName();
        m_frameTimes.clear();
        m_performanceWarmup = 0;
        m_performanceElapsed = 0;
        m_performanceSlow = 0;
    }
    const float dt = gEnv->pTimer->GetRealFrameTime();
    m_performanceWarmup += dt;
    if (m_performanceWarmup < 10.0f || dt <= 0) return;
    // Soldier load: bring in every hidden soldier at once, as the level's own enables do.
    if (m_performanceUnhide && gEnv->bServer && m_performanceWarmup > 30.0f)
    {
        m_performanceUnhide = false;
        unsigned enabled = 0;
        IActorIteratorPtr actors = GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
        {
            IScriptTable* table = actor->GetEntity()->GetScriptTable();
            if (actor->IsPlayer() || actor->GetHealth() <= 0 || !actor->GetEntity()->IsHidden() || !table ||
                table->GetValueType("Event_Enable") != svtFunction) continue;
            Script::CallMethod(table, "Event_Enable");
            ++enabled;
        }
        CryLogAlways("[CrysisCoop] PERF unhide enabled=%u", enabled);
    }
    // Destruction load: a blast every few seconds 10-18 m from a player, out of its radius.
    if (m_performanceBlasts && gEnv->bServer && m_performanceWarmup > 40.0f && (m_performanceStressTimer -= dt) <= 0)
    {
        m_performanceStressTimer = 3.0f;
        CGameRules* rules = GetGameRules();
        IActor* actor = nullptr;
        if (rules && rules->GetPlayerCount() > 0)
            actor = GetIGameFramework()->GetIActorSystem()->GetActor(rules->GetPlayer(m_performanceStressCount % rules->GetPlayerCount()));
        if (actor && actor->GetHealth() > 0)
        {
            const float angle = m_performanceStressCount * 2.39996f;
            const float distance = 10.0f + (m_performanceStressCount * 7 % 9);
            ExplosionInfo blast;
            blast.pos = actor->GetEntity()->GetWorldPos() + Vec3(cosf(angle) * distance, sinf(angle) * distance, 1.0f);
            blast.damage = 400;
            blast.radius = blast.physRadius = 6;
            blast.minRadius = blast.minPhysRadius = 3;
            blast.pressure = 2000;
            blast.hole_size = 3;
            blast.type = rules->GetHitTypeId("frag");
            rules->ServerExplosion(blast);
            ++m_performanceStressCount;
        }
    }
    m_frameTimes.push_back(dt);
    m_performanceElapsed += dt;
    m_performanceSlow += dt > 0.05f ? 1 : 0;
    if (m_performanceElapsed < 5.0f) return;
    std::sort(m_frameTimes.begin(), m_frameTimes.end());
    IPhysicalEntity** list = nullptr;
    const Vec3 extent(1e5f, 1e5f, 1e5f);
    const int awake = gEnv->pPhysicalWorld->GetEntitiesInBox(-extent, extent, list, ent_rigid);
    const int sleeping = gEnv->pPhysicalWorld->GetEntitiesInBox(-extent, extent, list, ent_sleeping_rigid);
    CryLogAlways("[CrysisCoop] PERF server=%d level=%s frames=%u avgMs=%.2f p95Ms=%.2f maxMs=%.2f over50ms=%u entities=%u awake=%d sleeping=%d blasts=%u",
        gEnv->bServer ? 1 : 0, m_performanceLevel.c_str(), unsigned(m_frameTimes.size()),
        m_performanceElapsed * 1000.0f / m_frameTimes.size(), m_frameTimes[(m_frameTimes.size() - 1) * 95 / 100] * 1000.0f,
        m_frameTimes.back() * 1000.0f, m_performanceSlow, gEnv->pEntitySystem->GetNumEntities(), awake, sleeping, m_performanceStressCount);
    m_frameTimes.clear();
    m_performanceElapsed = 0;
    m_performanceSlow = 0;
}

void CCoopGame::OnActionEvent(const SActionEvent& event)
{
    if (event.m_event == eAE_disconnected)
    {
        // The in-game menu can survive a disconnect. Clear the lobby's Flash
        // state before the next connection, including its opaque backdrop.
        CFlashMenuObject* menu = GetMenu();
        CFlashMenuScreen* screen = menu ? menu->GetMenuScreen(CFlashMenuObject::MENUSCREEN_FRONTENDINGAME) : nullptr;
        IFlashPlayer* player = screen && screen->IsLoaded() ? screen->GetFlashPlayer() : nullptr;
        if (player)
        {
            player->SetVariable("_root.CoopLobby", SFlashVarValue(false));
            player->SetVariable("_root.Root.MainMenu.MultiPlayer.GameLobby_M._visible", SFlashVarValue(true));
            // Once removed it is gone: asking again each frame only logs two Flash errors.
            if (player->IsAvailable("_root.Root.MainMenu.CoopLobbyBackdrop"))
                player->Invoke0("_root.Root.MainMenu.CoopLobbyBackdrop.removeMovieClip");
        }
        SplitScreen::OnDisconnected(event.m_value);
        m_intro.OnDisconnected();
        m_sceneSounds.StopAll("disconnected");
        m_menu.OnDisconnected(event.m_value);
        CCoopNat::OnDisconnected(event.m_value);
    }
    CGame::OnActionEvent(event);
    if (event.m_event == eAE_inGame) m_intro.OnInGame();
    if (event.m_event <= eAE_clientDisconnected || event.m_event == eAE_inGame)
        CryLogAlways("[CrysisCoop] NetworkEvent type=%d value=%d description=%s",
            static_cast<int>(event.m_event), event.m_value, event.m_description ? event.m_description : "");
}

void CCoopGame::Shutdown()
{
    CryLogAlways("[CrysisCoop] Shutdown begin");
    SplitScreen::OnClosing();
    if (g_untold && gEnv->pConsole) gEnv->pConsole->RemoveConsoleVarSink(g_untold);
    CCoopMaster::Shutdown();
    CCoopNat::Shutdown();
    CoopSpawnTemplates::Shutdown();
    m_menu.Shutdown();
    m_splitMenu.Shutdown();
    m_intro.Shutdown(*this);
    m_itemConfiguration.Shutdown(GetIGameFramework());
    m_sceneSounds.Shutdown(GetIGameFramework());
    UnregisterTerrainSprites(GetIGameFramework());
    m_networkProbe.Shutdown(*this);
    m_aiProbe.Shutdown(*this);
    gEnv->pConsole->RemoveCommand("coop_status");
    SplitTest::Shutdown();
    SplitScreen::StopWatchingVars();
    // The SDK owns the placement-constructed game's shutdown/destruction path.
    CGame::Shutdown();
}
