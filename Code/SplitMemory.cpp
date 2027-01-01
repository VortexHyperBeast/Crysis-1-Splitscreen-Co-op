// "split_test memory <name>": what this program holds in memory, into PlayerN\memory-<name>.txt (Server\... for the server). One line for
// each part of the engine, each texture, mesh and kind of entity, so that the lists of two visits to the same chapter can be compared.
#include "StdAfx.h"
#include "SplitTest.h"
#include "SplitScreen.h"
#include <windows.h>
#include <IAISystem.h>
#include <ICryAnimation.h>
#include <IEntitySystem.h>
#include <IFlowSystem.h>
#include <IRenderer.h>
#include <IRenderMesh.h>
#include <IResourceCollector.h>
#include <IShader.h>
#include <ISound.h>
#include <CrySizer.h>
#include <map>
#include <unordered_set>
#include <vector>

namespace
{
struct Collector : public IResourceCollector
{
    bool AddResource(const char*, const uint32) override { return true; }
    void AddInstance(const char*, void*) override {}
    void OpenDependencies(const char*) override {}
    void CloseDependencies() override {}
};

// Adds up what the parts of the engine say about themselves; everything counts once.
class Adder : public ICrySizer
{
public:
    size_t total = 0;
    void Release() override {}
    size_t GetTotalSize() override { return total; }
    bool AddObject(const void* object, size_t bytes, int) override
    {
        if (!object || !bytes || !m_seen.insert(object).second) return false;
        total += bytes;
        return true;
    }
    IResourceCollector& GetResourceCollector() override { return m_collector; }
    void Push(const char*) override {}
    void PushSubcomponent(const char*) override {}
    void Pop() override {}
private:
    std::unordered_set<const void*> m_seen;
    Collector m_collector;
};

using Ask = void (*)(Adder&);
// A part that does not bear being asked costs its line, not the game.
bool Asked(Ask ask, Adder& adder)
{
    __try { ask(adder); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The renderer gives the place of a number (IronSight.cpp reads it like that); a small value is the number itself.
int Count(int query)
{
    const void* place = gEnv->pRenderer->EF_Query(query);
    if (INT_PTR(place) >= 0 && INT_PTR(place) < 65536) return int(INT_PTR(place));
    int count = 0;
    SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), place, &count, sizeof(count), &read) && count > 0 && count < 500000 ? count : 0;
}

struct Sum { int count = 0; double bytes = 0; };
typedef std::map<string, Sum> Sums;
void Add(Sums& sums, const char* name, double bytes)
{
    Sum& sum = sums[name && *name ? name : "(no name)"];
    ++sum.count;
    sum.bytes += bytes;
}

// Plain arrays only: nothing here needs to be taken down when a bad pointer ends it.
bool ReadTexture(ITexture* texture, const char*& name, int& bytes)
{
    __try { name = texture->GetName(); bytes = texture->GetDeviceDataSize(); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadMesh(IRenderMesh* mesh, const char*& name, int& bytes)
{
    __try
    {
        name = mesh->GetSourceName();
        bytes = mesh->GetMemoryUsage(nullptr, IRenderMesh::MEM_USAGE_ONLY_SYSTEM) + mesh->GetMemoryUsage(nullptr, IRenderMesh::MEM_USAGE_ONLY_VIDEO);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Fill(int query, void** list)
{
    __try { gEnv->pRenderer->EF_Query(query, INT_PTR(list)); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void Write(FILE* file, const char* kind, const Sums& sums)
{
    for (const auto& sum : sums) fprintf(file, "%s;%s;%d;%.0f\n", kind, sum.first.c_str(), sum.second.count, sum.second.bytes);
}
}

void SplitTest::Memory(const char* label)
{
    if (!Enabled()) return;
    string name, folder = SplitScreen::DataFolder(), part;
    for (const char* c = label; *c; ++c) if (isalnum(static_cast<unsigned char>(*c))) name += *c;
    if (folder.empty() || name.empty()) return;
    if (gEnv->bServer) part = "\\Server\\"; else part.Format("\\Player%d\\", SplitScreen::Profile());
    const string path = folder + part + "memory-" + name + ".txt";
    FILE* file = fopen(path.c_str(), "w");
    if (!file) { CryLogAlways("[SplitTest] MEMORY cannot write"); return; }

    // All pages of the program, by what they are. Large pieces come from the graphics driver and big buffers, small ones from the heaps.
    Sums pages;
    MEMORY_BASIC_INFORMATION page;
    for (const char* at = nullptr; VirtualQuery(at, &page, sizeof(page)); at = static_cast<const char*>(page.BaseAddress) + page.RegionSize)
        if (page.State == MEM_COMMIT)
            Add(pages, page.Type == MEM_IMAGE ? "programs" : page.Type == MEM_MAPPED ? "mapped files" : page.RegionSize >= 16 << 20 ? "private, pieces from 16 MB" :
                page.RegionSize >= 1 << 20 ? "private, pieces from 1 MB" : "private, smaller", double(page.RegionSize));
    Write(file, "pages", pages);

    struct { const char* name; bool there; Ask ask; } const parts[] = {
        { "3d engine", gEnv->p3DEngine != nullptr, [](Adder& a) { gEnv->p3DEngine->GetMemoryUsage(&a); } },
        { "renderer", gEnv->pRenderer != nullptr, [](Adder& a) { gEnv->pRenderer->GetMemoryUsage(&a); } },
        { "characters", gEnv->pCharacterManager != nullptr, [](Adder& a) { gEnv->pCharacterManager->GetMemoryUsage(&a); } },
        { "entities", gEnv->pEntitySystem != nullptr, [](Adder& a) { gEnv->pEntitySystem->GetMemoryStatistics(&a); } },
        { "ai", gEnv->pAISystem != nullptr, [](Adder& a) { gEnv->pAISystem->GetMemoryStatistics(&a); } },
        { "flow graphs", gEnv->pFlowSystem != nullptr, [](Adder& a) { gEnv->pFlowSystem->GetMemoryStatistics(&a); } },
        { "physics", gEnv->pPhysicalWorld != nullptr, [](Adder& a) { gEnv->pPhysicalWorld->GetMemoryStatistics(&a); } },
        { "scripts", gEnv->pScriptSystem != nullptr, [](Adder& a) { gEnv->pScriptSystem->GetMemoryStatistics(&a); } },
        { "sound", gEnv->pSoundSystem != nullptr, [](Adder& a) { gEnv->pSoundSystem->GetMemoryUsage(&a); } } };
    for (const auto& one : parts)
    {
        if (!one.there) continue;
        Adder adder;
        const bool good = Asked(one.ask, adder);
        fprintf(file, "part;%s%s;1;%.0f\n", one.name, good ? "" : " (broke off)", double(adder.total));
    }
    if (gEnv->pCharacterManager)
    {
        ICharacterManager::Statistics all = {};
        gEnv->pCharacterManager->GetStatistics(all);
        fprintf(file, "characters;instances;%u;0\ncharacters;models;%u;0\n", all.numCharacters, all.numCharModels);
    }

    Sums entities;
    for (IEntityItPtr it = gEnv->pEntitySystem->GetEntityIterator(); IEntity* entity = it->Next();) Add(entities, entity->GetClass()->GetName(), 0);
    Write(file, "entity", entities);

    int textures = 0, meshes = 0;
    if (gEnv->bClient && !gEnv->bServer && gEnv->pRenderer)
    {
        Sums sums;
        const char* title = nullptr;
        int bytes = 0;
        // Room to spare: a loading thread may add some between the two questions.
        std::vector<void*> list((textures = Count(EFQ_GetAllTextures)) + 4096, nullptr);
        if (textures && Fill(EFQ_GetAllTextures, &list[0]))
            for (int i = 0; i < textures; ++i) if (list[i] && ReadTexture(static_cast<ITexture*>(list[i]), title, bytes)) Add(sums, title, bytes);
        Write(file, "texture", sums);
        sums.clear();
        list.assign((meshes = Count(EFQ_GetAllMeshes)) + 4096, nullptr);
        if (meshes && Fill(EFQ_GetAllMeshes, &list[0]))
            for (int i = 0; i < meshes; ++i) if (list[i] && ReadMesh(static_cast<IRenderMesh*>(list[i]), title, bytes)) Add(sums, title, bytes);
        Write(file, "mesh", sums);
    }
    fclose(file);
    CryLogAlways("[SplitTest] MEMORY %s textures=%d meshes=%d", name.c_str(), textures, meshes);
}
