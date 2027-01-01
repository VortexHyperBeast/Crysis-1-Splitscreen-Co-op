// "split_test memory <name>": what this program holds in memory, into PlayerN\memory-<name>.txt (Server\... for the server). One line for
// each part of the engine, each texture, mesh and kind of entity, so that the lists of two visits to the same chapter can be compared.
#include "StdAfx.h"
#include "SplitTest.h"
#include "SplitScreen.h"
#include <windows.h>
#define PSAPI_VERSION 2   // in kernel32, no library more
#include <psapi.h>
#include <IAISystem.h>
#include <ICryAnimation.h>
#include <IEntitySystem.h>
#include <IFlowSystem.h>
#include <IRenderer.h>
#include <IRenderMesh.h>
#include <IResourceCollector.h>
#include <IShader.h>
#include <ISound.h>
#include <IStatObj.h>
#include <I3DEngine.h>
#include <CrySizer.h>
#include <map>
#include <set>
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
bool ReadMeshType(IRenderMesh* mesh, const char*& type, int& vertices)
{
    __try { type = mesh->GetTypeName(); vertices = mesh->GetVertCount(); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// One heap of Windows: what is in use in it, and what it keeps without using it (holes). Stops after 5 seconds.
struct HeapSum { double used, holes; int blocks; bool whole; };
const int kBigMost = 20000;
const void* g_big[kBigMost];   // where the heaps have their pieces; no memory may be asked for while a heap is held
int g_bigs = 0;
// Who made the blocks of a heap: a C++ object begins with the address of its class, which lies inside the program file that made it. Blocks
// without one count by their size alone. One entry for each kind; plain arrays, as nothing may be asked for while a heap is held.
struct Module { const char* from; const char* to; char name[40]; };
Module g_modules[400];
const char* g_lowest = nullptr;
const char* g_highest = nullptr;
int g_moduleCount = 0;
struct Kind { const char* mark; int module; unsigned size; int count; double bytes; };
const int kKinds = 1 << 16;
Kind g_kinds[kKinds];
int g_kindCount = 0;
void FindModules()
{
    HMODULE all[400];
    DWORD bytes = 0;
    g_moduleCount = 0;
    if (!EnumProcessModules(GetCurrentProcess(), all, sizeof(all), &bytes)) return;
    for (DWORD i = 0; i < bytes / sizeof(HMODULE) && i < 400; ++i)
    {
        MODULEINFO info;
        Module& one = g_modules[g_moduleCount];
        if (!GetModuleInformation(GetCurrentProcess(), all[i], &info, sizeof(info)) || !GetModuleBaseNameA(GetCurrentProcess(), all[i], one.name, sizeof(one.name))) continue;
        one.from = static_cast<const char*>(info.lpBaseOfDll);
        one.to = one.from + info.SizeOfImage;
        if (!g_moduleCount || one.from < g_lowest) g_lowest = one.from;
        if (!g_moduleCount || one.to > g_highest) g_highest = one.to;
        ++g_moduleCount;
    }
}
void CountKind(const PROCESS_HEAP_ENTRY& entry)
{
    const char* mark = nullptr;
    int module = -1;
    const char* const* words = static_cast<const char* const*>(entry.lpData);
    for (unsigned w = 0; w < 4 && module < 0 && (w + 1) * sizeof(char*) <= entry.cbData; ++w)
        for (int m = 0; words[w] >= g_lowest && words[w] < g_highest && m < g_moduleCount; ++m)
            if (words[w] >= g_modules[m].from && words[w] < g_modules[m].to) { mark = words[w]; module = m; break; }
    const unsigned size = entry.cbData;
    unsigned place = unsigned((reinterpret_cast<UINT_PTR>(mark) >> 3) * 31 + size * 2654435761u) & (kKinds - 1);
    for (int tries = 0; tries < 64; ++tries, place = (place + 1) & (kKinds - 1))
    {
        Kind& kind = g_kinds[place];
        if (!kind.count) { kind.mark = mark; kind.module = module; kind.size = size; ++g_kindCount; }
        else if (kind.mark != mark || kind.size != size) continue;
        ++kind.count;
        kind.bytes += size;
        return;
    }
}
void WalkHeap(HANDLE heap, HeapSum& sum)
{
    __try
    {
        if (!HeapLock(heap)) return;
        __try
        {
            const DWORD begin = GetTickCount();
            PROCESS_HEAP_ENTRY entry;
            entry.lpData = nullptr;
            while (HeapWalk(heap, &entry))
            {
                if ((++sum.blocks & 4095) == 0 && GetTickCount() - begin > 5000) { sum.whole = false; break; }
                if (entry.wFlags & PROCESS_HEAP_REGION) { if (g_bigs < kBigMost) g_big[g_bigs++] = entry.lpData; }
                else if (entry.wFlags & PROCESS_HEAP_ENTRY_BUSY)
                {
                    sum.used += entry.cbData;
                    CountKind(entry);
                    if (entry.cbData >= 512 << 10 && g_bigs < kBigMost) g_big[g_bigs++] = entry.lpData;   // such a block has a piece of its own
                }
                else if (!(entry.wFlags & PROCESS_HEAP_UNCOMMITTED_RANGE)) sum.holes += entry.cbData;
            }
        }
        __finally { HeapUnlock(heap); }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { sum.whole = false; }
}
// Meshes that hide what is behind them ("OcclusionProxy"): test181 had 435 more of them after every three chapters, with names that
// are no names any more, so their objects are gone. One belongs to nobody if it was there in an earlier chapter and no loaded object
// has its name.
std::set<IRenderMesh*> g_earlier;   // as it was at the last "memory chapters<n>"
bool IsProxy(IRenderMesh* mesh, char* name, int size)
{
    __try
    {
        const char* type = mesh->GetTypeName();
        if (!type || strcmp(type, "OcclusionProxy")) return false;
        const char* source = mesh->GetSourceName();
        int i = 0;
        for (; source && source[i] && i < size - 1; ++i) name[i] = source[i];
        name[i] = 0;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { name[0] = 0; return true; }
}
bool ReadObjects(IStatObj** list, int& count)
{
    __try { gEnv->p3DEngine->GetLoadedStatObjArray(list, count); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadPath(IStatObj* object, char* name, int size)
{
    __try { const char* path = object->GetFilePath(); if (!path) return false; lstrcpynA(name, path, size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool DropMesh(IRenderMesh* mesh)
{
    __try { gEnv->pRenderer->DeleteRenderMesh(mesh); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Gives back what the heap keeps without using it.
bool TidyHeap(HANDLE heap)
{
    __try { HeapCompact(heap, 0); return true; }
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

// Counts them; with drop it also takes away those that belong to nobody (a test only: what do they hold at the graphics driver?).
static void Proxies(const char* label, bool drop)
{
    if (!gEnv->bClient || gEnv->bServer || !gEnv->pRenderer || !gEnv->p3DEngine) return;
    char name[260] = "";
    int objects = 0;
    std::set<string> names;
    if (!ReadObjects(nullptr, objects) || objects <= 0 || objects > 200000) return;
    std::vector<IStatObj*> loaded(objects + 4096, nullptr);
    if (!ReadObjects(&loaded[0], objects)) return;
    for (IStatObj* object : loaded) if (object && ReadPath(object, name, sizeof(name))) { string path = name; path.MakeLower(); names.insert(path); }
    std::set<IRenderMesh*> found;
    std::vector<void*> list(Count(EFQ_GetAllMeshes) + 4096, nullptr);
    if (!Fill(EFQ_GetAllMeshes, &list[0])) return;
    int nameless = 0, nobodys = 0, dropped = 0;
    for (void* one : list)
    {
        IRenderMesh* mesh = static_cast<IRenderMesh*>(one);
        if (!mesh || !IsProxy(mesh, name, sizeof(name))) continue;
        string path = name;
        path.MakeLower();
        const bool known = !path.empty() && names.count(path) != 0;
        if (!known) ++nameless;
        if (!known && g_earlier.count(mesh))
        {
            ++nobodys;
            if (drop && DropMesh(mesh)) { ++dropped; continue; }
        }
        found.insert(mesh);
    }
    CryLogAlways("[SplitTest] MEMORY proxies %s all=%d without_object=%d also_there_before=%d dropped=%d objects=%d", label, int(found.size()) + dropped, nameless, nobodys, dropped, objects);
    if (!strnicmp(label, "chapters", 8) || drop) g_earlier.swap(found);
}

// "split_test memory free": does Windows get anything back when the heaps are tidied up?
static void Free()
{
    PROCESS_MEMORY_COUNTERS_EX before = {}, after = {};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&before), sizeof(before));
    const DWORD begin = GetTickCount();
    // HeapOptimizeResources, Windows 8.1 and later; the SDK headers in use may not know it.
    struct { DWORD version, flags; } all = { 1, 0 };
    const BOOL good = HeapSetInformation(nullptr, static_cast<HEAP_INFORMATION_CLASS>(3), &all, sizeof(all));
    HANDLE heaps[256];
    const DWORD count = GetProcessHeaps(256, heaps);
    for (DWORD i = 0; i < count && i < 256; ++i) TidyHeap(heaps[i]);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&after), sizeof(after));
    CryLogAlways("[SplitTest] MEMORY free private=%.0fMB before=%.0fMB optimize=%d heaps=%u took=%ums", after.PrivateUsage / 1048576.0, before.PrivateUsage / 1048576.0,
        good ? 1 : 0, unsigned(count), unsigned(GetTickCount() - begin));
}

void SplitTest::Memory(const char* label)
{
    if (!Enabled()) return;
    if (!stricmp(label, "trace")) { TraceObjects(); return; }
    if (!stricmp(label, "free")) Free();
    Proxies(label, !stricmp(label, "drop"));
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

    // Whose pieces they are: each heap by its number (the order stays the same while the program runs), and the large pieces that belong to
    // none, which the graphics driver and others ask Windows for directly. wc = write-combined, that is memory shared with the graphics card.
    HANDLE heaps[256];
    const DWORD heapCount = GetProcessHeaps(256, heaps);
    g_bigs = 0;
    FindModules();
    for (DWORD i = 0; i < heapCount && i < 256; ++i)
    {
        HeapSum sum = { 0, 0, 0, true };
        memset(g_kinds, 0, sizeof(g_kinds));
        g_kindCount = 0;
        WalkHeap(heaps[i], sum);
        for (const Kind& kind : g_kinds)
            if (kind.count >= 50 || kind.bytes >= 1 << 20)
                if (kind.module < 0) fprintf(file, "block;%02u %u bytes, unknown;%d;%.0f\n", unsigned(i), kind.size, kind.count, kind.bytes);
                else fprintf(file, "block;%02u %u bytes, %s+%llx;%d;%.0f\n", unsigned(i), kind.size, g_modules[kind.module].name, (unsigned long long)(kind.mark - g_modules[kind.module].from), kind.count, kind.bytes);
        fprintf(file, "heap;%02u used%s;%d;%.0f\nheap;%02u holes;0;%.0f\n", unsigned(i), sum.whole ? "" : " (not whole)", sum.blocks, sum.used, unsigned(i), sum.holes);
    }
    std::set<const void*> owned;
    for (int i = 0; i < g_bigs; ++i) if (VirtualQuery(g_big[i], &page, sizeof(page))) owned.insert(page.AllocationBase);
    Sums pieces;
    for (const char* at = nullptr; VirtualQuery(at, &page, sizeof(page)); at = static_cast<const char*>(page.BaseAddress) + page.RegionSize)
    {
        if (page.State != MEM_COMMIT || page.Type != MEM_PRIVATE) continue;
        string what;
        const unsigned kilobytes = unsigned(page.RegionSize >> 10);
        unsigned size = 64;
        while (size < kilobytes) size *= 2;
        what.Format("%s%s up to %u KB", owned.count(page.AllocationBase) ? "heap" : "no heap", page.Protect & PAGE_WRITECOMBINE ? " wc" : page.Protect & PAGE_GUARD ? " stack" : "", size);
        Add(pieces, what.c_str(), double(page.RegionSize));
    }
    Write(file, "piece", pieces);
    WriteObjects(file);
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    fprintf(file, "program;handles;%u;0\n", unsigned(handles));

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
        Sums types;
        list.assign((meshes = Count(EFQ_GetAllMeshes)) + 4096, nullptr);
        if (meshes && Fill(EFQ_GetAllMeshes, &list[0]))
            for (int i = 0; i < meshes; ++i) if (list[i] && ReadMesh(static_cast<IRenderMesh*>(list[i]), title, bytes)) 
            {
                Add(sums, title, bytes);
                const char* type = nullptr;
                int vertices = 0;
                if (!ReadMeshType(static_cast<IRenderMesh*>(list[i]), type, vertices)) continue;
                string kind;
                kind.Format("%s%s", type && *type ? type : "(no type)", vertices ? "" : ", empty");
                Add(types, kind.c_str(), bytes);
            }
        Write(file, "meshtype", types);
        Write(file, "mesh", sums);
    }
    fclose(file);
    CryLogAlways("[SplitTest] MEMORY %s textures=%d meshes=%d", name.c_str(), textures, meshes);
}
