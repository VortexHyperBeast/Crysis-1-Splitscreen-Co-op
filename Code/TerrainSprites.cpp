#include "StdAfx.h"
#include "TerrainSprites.h"
#include <IConsole.h>
#include <IGameFramework.h>
#include <ILevelSystem.h>

namespace
{
// CryEngine bug: once a process has loaded a level without a terrain texture
// (terrain/cover.ctc; Core and Fleet hide their terrain), every later level draws
// its far vegetation sprites black in the alpha-tested pass, the one that samples
// the terrain texture under each sprite. Single player shows it too (map core,
// then map tank); the campaign never loads a terrain level after those two, but
// co-op hosts any level from the menu in the same process. Regenerating sprites
// does not recover them; the alpha-blended pass draws them correctly.
class CTerrainSprites final : public ILevelSystemListener
{
public:
    void OnLevelNotFound(const char*) override {}
    void OnLoadingStart(ILevelInfo*) override {}
    void OnLoadingError(ILevelInfo*, const char*) override {}
    void OnLoadingProgress(ILevelInfo*, int) override {}
    void OnLoadingComplete(ILevel* level) override
    {
        if (!level || !gEnv->pRenderer || !gEnv->bClient) return;
        string path = level->GetLevelInfo()->GetPath();
        path += "/terrain/cover.ctc";
        const bool textured = gEnv->pCryPak->IsFileExist(path.c_str());
        if (!textured)
            m_untexturedLoaded = true;
        else if (m_untexturedLoaded)
            BlendSprites();
    }

private:
    void BlendSprites()
    {
        if (m_blended) return;
        ICVar* blend = gEnv->pConsole->GetCVar("r_VegetationSpritesAlphaBlend");
        if (!blend) return;
        // A cheat variable the server also syncs to joining clients: keep it local.
        blend->SetFlags((blend->GetFlags() | VF_NOT_NET_SYNCED) & ~VF_CHEAT);
        blend->ForceSet("1");
        m_blended = blend->GetIVal() == 1;
    }

    bool m_untexturedLoaded = false;
    bool m_blended = false;
};

CTerrainSprites g_terrainSprites;
}

void RegisterTerrainSprites(IGameFramework* framework)
{
    framework->GetILevelSystem()->AddListener(&g_terrainSprites);
}

void UnregisterTerrainSprites(IGameFramework* framework)
{
    framework->GetILevelSystem()->RemoveListener(&g_terrainSprites);
}
