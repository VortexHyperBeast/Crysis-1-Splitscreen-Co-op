#pragma once

#include "Game.h"
#include "NetworkProbe.h"
#include "AIProbe.h"
#include "CoopIntro.h"
#include "CoopMenu.h"
#include "CoopSceneSounds.h"
#include "CoopCombat.h"
#include "SplitMenu.h"

class CCoopGame final : public CGame
{
public:
    bool Init(IGameFramework* framework) override;
    bool CompleteInit() override;
    int Update(bool haveFocus, unsigned int updateFlags) override;
    void Shutdown() override;
    void OnActionEvent(const SActionEvent& event) override;
    CCoopIntro& Intro() { return m_intro; }
    CCoopMenu& Menu() { return m_menu; }
    CSplitMenu& SplitMenu() { return m_splitMenu; }
    CCoopSceneSounds& SceneSounds() { return m_sceneSounds; }

private:
    void UpdatePerformance();
    bool m_performanceProbe = false;
    string m_performanceLevel;
    float m_performanceWarmup = 0;
    float m_performanceElapsed = 0;
    unsigned m_performanceSlow = 0;
    bool m_performanceBlasts = false;
    bool m_performanceUnhide = false;
    float m_performanceStressTimer = 0;
    unsigned m_performanceStressCount = 0;
    std::vector<float> m_frameTimes;
    bool m_smokeTest = false;
    bool m_ready = false;
    unsigned int m_smokeFrames = 0;
    CNetworkProbe m_networkProbe;
    CAIProbe m_aiProbe;
    CCoopIntro m_intro;
    CCoopMenu m_menu;
    CSplitMenu m_splitMenu;
    CCoopSceneSounds m_sceneSounds;
    CCoopItemConfiguration m_itemConfiguration;
};
