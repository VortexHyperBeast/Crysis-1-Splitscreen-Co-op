#include "StdAfx.h"
#include "CoopLobby.h"
#include "CoopGame.h"
#include "CoopMenu.h"
#include "CoopMode.h"
#include "CoopRules.h"
#include "Actor.h"
#include "SplitScreen.h"
#include "Menus/FlashMenuObject.h"
#include "Menus/FlashMenuScreen.h"

namespace
{
const char MultiPlayerPath[] = "_root.Root.MainMenu.MultiPlayer.";
const char ScreenPath[] = "_root.Root.MainMenu.MultiPlayer.CreateGame_M.CreateGame.CreateGame_Controls.";
// The team readied once; the campaign's next levels follow without a lobby.
bool g_started = false;
}

void CCoopLobby::Init()
{
    const char* start = CoopMode::LobbyStart();
    m_enabled = gEnv->bServer && start && !g_started;
    if (m_enabled)
    {
        m_start = CCoopMenu::StartId(atoi(start));
        CryLogAlways("[CrysisCoop] LOBBY open start=%s", start);
    }
}

void CCoopLobby::OnReady(int channel, bool ready)
{
    if (!m_enabled || m_done) return;
    if (ready) m_ready.insert(channel); else m_ready.erase(channel);
    CryLogAlways("[CrysisCoop] LOBBY ready channel=%d ready=%d", channel, ready ? 1 : 0);
}

void CCoopLobby::UpdateServer(CCoopRules& rules)
{
    if (!m_enabled || m_done) return;
    auto* framework = g_pGame->GetIGameFramework();
    std::vector<int> channels;
    string rows;
    bool allReady = true;
    for (int channel : rules.Channels())
    {
        INetChannel* net = framework->GetNetChannel(channel);
        if (!net) continue;
        channels.push_back(channel);
        CActor* actor = rules.GetActorByChannelId(channel);
        // A player who is still loading cannot be ready yet.
        // Split-screen windows say ready by themselves once their loading screen is gone.
        const EState state = !actor ? eState_Loading : m_ready.count(channel) ? eState_Ready : eState_Waiting;
        allReady = allReady && state == eState_Ready;
        string row;
        // A connecting channel may have no nickname yet; the screen names the row.
        const char* name = actor ? actor->GetEntity()->GetName() : net->GetNickname();
        row.Format("%s\x1f%d", name ? name : "", int(state));
        if (!rows.empty()) rows += "\x1e";
        rows += row;
    }
    for (auto it = m_ready.begin(); it != m_ready.end(); )
        if (std::find(channels.begin(), channels.end(), *it) == channels.end()) it = m_ready.erase(it); else ++it;
    // The opening is played by one to four players.
    // A split-screen window that closed or crashed while loading must not keep the others
    // waiting for good: after two minutes (online: one) with everyone else ready the game starts without it.
    const bool shortTeam = allReady && !channels.empty() && int(channels.size()) < SplitScreen::AutoStartPlayers();
    if (!shortTeam) m_shortSince = -1;
    else if (m_shortSince < 0) m_shortSince = gEnv->pTimer->GetCurrTime();
    const bool startShort = shortTeam && gEnv->pTimer->GetCurrTime() - m_shortSince >= (SplitScreen::CurrentTeam().online ? 60 : 120);
    if (startShort && SplitScreen::MayBegin()) CryLogAlways("[CrysisCoop] LOBBY missing players: starting with %u of %d", unsigned(channels.size()), SplitScreen::AutoStartPlayers());
    // Online co-op: not before the host's START, so that the players on other PCs have time to join.
    if (SplitScreen::MayBegin() && (startShort || (allReady && !channels.empty() && int(channels.size()) >= SplitScreen::AutoStartPlayers())))
    {
        m_done = true;
        g_started = true;
        CryLogAlways("[CrysisCoop] LOBBY start players=%u", unsigned(channels.size()));
        Publish(rules, channels, rows);
        return;
    }
    // Repeat now and then: a client still loading may miss a state.
    const float now = gEnv->pTimer->GetCurrTime();
    if (rows == m_published && now < m_nextPublish) return;
    if (rows != m_published) CryLogAlways("[CrysisCoop] LOBBY players %s", rows.c_str());
    Publish(rules, channels, rows);
}

void CCoopLobby::Publish(CCoopRules& rules, const std::vector<int>& channels, const string& rows)
{
    m_published = rows;
    m_nextPublish = gEnv->pTimer->GetCurrTime() + 2;
    for (size_t i = 0; i < channels.size(); ++i)
        rules.SendLobbyState(channels[i], m_start, rows, int(i), m_done);
}

void CCoopLobby::OnState(const string& start, const string& rows, int self, bool done)
{
    if (!m_known || rows != m_rows || done != m_done)
        CryLogAlways("[CrysisCoop] LOBBY state self=%d done=%d players %s", self, done ? 1 : 0, rows.c_str());
    m_known = true;
    m_start = start;
    m_rows = rows;
    m_done = done;
    m_dirty = true;
    // Rows are "name\x1fstate"; find this player's state.
    m_selfReady = false;
    int index = 0;
    for (size_t begin = 0; begin <= rows.size(); ++index)
    {
        size_t end = rows.find('\x1e', begin);
        if (end == string::npos) end = rows.size();
        const size_t mark = rows.find('\x1f', begin);
        if (index == self && mark < end) m_selfReady = atoi(rows.c_str() + mark + 1) == eState_Ready;
        begin = end + 1;
    }
}

void CCoopLobby::UpdateClient(CCoopRules& rules)
{
    CFlashMenuObject* menu = g_pGame->GetMenu();
    if (!m_known || !menu || !gEnv->bClient) return;
    if (m_done)
    {
        SplitScreen::SetLobbyWaiting(false);
        CFlashMenuScreen* screen = menu->GetMenuScreen(CFlashMenuObject::MENUSCREEN_FRONTENDINGAME);
        IFlashPlayer* player = screen && screen->IsLoaded() ? screen->GetFlashPlayer() : nullptr;
        if (player)
        {
            player->SetVariable("_root.CoopLobby", SFlashVarValue(false));
            player->SetVariable("_root.Root.MainMenu.MultiPlayer.GameLobby_M._visible", SFlashVarValue(true));
            // Once removed it is gone: asking again each frame only logs two Flash errors.
            if (player->IsAvailable("_root.Root.MainMenu.CoopLobbyBackdrop"))
                player->Invoke0("_root.Root.MainMenu.CoopLobbyBackdrop.removeMovieClip");
        }
        if (m_resumeDisabled && player && player->IsAvailable("_root.setResumeEnabled"))
        {
            player->Invoke1("_root.setResumeEnabled", true);
            m_resumeDisabled = false;
        }
        if (m_shown)
        {
            m_shown = false;
            if (menu->IsActive()) menu->ShowInGameMenu(false);
        }
        return;
    }
    if (!g_pGame->GetIGameFramework()->GetClientActor()) return;
    const float now = gEnv->pTimer->GetAsyncTime().GetSeconds();
    // Split-screen: nobody presses READY. A window is ready once it has drawn its
    // level for a few seconds, so the opening scene starts in every window at once
    // (a window still on its loading screen would join the scene late).
    if (SplitScreen::Enabled() && !m_selfReady && !g_pGame->GetIGameFramework()->IsInLevelLoad())
    {
        if (m_loadedSince <= 0) m_loadedSince = now;
        if (now - m_loadedSince >= 3 && now >= m_nextAutoReady)
        {
            m_nextAutoReady = now + 1;
            CryLogAlways("[SplitScreen] Lobby: ready (loaded %.1f s)", now - m_loadedSince);
            rules.SendLobbyReady(true);
        }
    }
    // Split-screen: no Flash lobby (it is built for a LAN host and shows its setup
    // page while it opens); the split menu draws a waiting screen instead.
    if (SplitScreen::Enabled())
    {
        SplitScreen::SetLobbyWaiting(true);
        return;
    }
    // The lobby stays on screen until the game starts.
    if (!menu->IsActive())
    {
        menu->ShowInGameMenu(true);
        m_shown = true;
        m_lanOpened = false;
        m_screenSeen = false;
        m_restorePage = false;
        m_nextOpen = now + 1;
    }
    CFlashMenuScreen* screen = menu->GetMenuScreen(CFlashMenuObject::MENUSCREEN_FRONTENDINGAME);
    IFlashPlayer* player = screen && screen->IsLoaded() ? screen->GetFlashPlayer() : nullptr;
    if (!player) return;
    // Use the original in-game menu's disabled state, including its keyboard
    // shortcut, while the server is still waiting for the team.
    SFlashVarValue resume(true);
    if (player->GetVariable("_root.ResumeEnabled", &resume) && resume.GetType() == SFlashVarValue::eBool && resume.GetBool())
    {
        player->Invoke1("_root.setResumeEnabled", false);
        m_resumeDisabled = true;
    }
    const string screenPath = ScreenPath;
    // Selecting another section hides MultiPlayer but leaves CreateGame alive.
    // Returning resets the section's timeline to its first frame; merely
    // checking for the old lobby clip would leave both screens overlaid.
    SFlashVarValue visible(false);
    if (m_screenSeen && player->GetVariable("_root.Root.MainMenu.MultiPlayer._visible", &visible) &&
        visible.GetType() == SFlashVarValue::eBool && !visible.GetBool())
    {
        m_restorePage = true;
        m_lanOpened = false;
        return;
    }
    if (m_restorePage || !player->IsAvailable((screenPath + "coopLobbyState").c_str()))
    {
        m_dirty = true;
        const string multiPlayer = MultiPlayerPath;
        if (now < m_nextOpen || !player->IsAvailable((multiPlayer + "CreateGame_M.CreateGame").c_str())) return;
        if (!m_lanOpened)
        {
            // The section's LAN state, as when the menu reopens on the LAN lobby.
            player->Invoke1((multiPlayer + "MultiPlayer.gotoAndStop").c_str(), "3jump");
            m_lanOpened = true;
            m_nextOpen = now + 0.7f;
            return;
        }
        // What the LAN lobby's Create Game button does, with the screen in its lobby view.
        m_lanOpened = false;
        m_nextOpen = now + 2;
        CCoopMenu::ProvideTexts();
        player->SetVariable("_root.CoopLobby", SFlashVarValue(true));
        player->SetVariable("_root.CreateServer", SFlashVarValue(1));
        player->Invoke1((multiPlayer + "GameLobby_M.gotoAndPlay").c_str(), "close");
        player->Invoke1((multiPlayer + "CreateGame_M.CreateGame.gotoAndPlay").c_str(), "open");
        m_restorePage = false;
        m_dirty = true;
        CryLogAlways("[CrysisCoop] LOBBY screen open requested");
        return;
    }
    m_screenSeen = true;
    if (m_dirty)
    {
        m_dirty = false;
        const string address = static_cast<CCoopGame*>(g_pGame)->Menu().HostAddress();
        SFlashVarValue args[5] = { CCoopMenu::StartName(m_start), CCoopMenu::StartDescription(m_start),
            address.c_str(), m_rows.c_str(), m_selfReady };
        player->Invoke((screenPath + "coopLobbyState").c_str(), args, 5);
    }
    // The ready button only asks; the server's state decides.
    SFlashVarValue toggle(false);
    if (player->GetVariable("_root.CoopLobbyToggle", &toggle) && toggle.GetType() == SFlashVarValue::eBool && toggle.GetBool())
    {
        player->SetVariable("_root.CoopLobbyToggle", SFlashVarValue(false));
        rules.SendLobbyReady(!m_selfReady);
    }
}
