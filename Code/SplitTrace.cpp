// "split_test memory trace" (tests only): from then on every Direct3D 10 object that is made is noted, with its kind and who asked for it,
// and crossed out when Direct3D really takes it down. The next memory lists say what is still there: lines "d3d" (all) and "d3dold"
// (made before the list before). test182: about 6,450 objects more after every three chapters, each with 4 KB or more in the driver.
#include "StdAfx.h"
#include "SplitTest.h"
#include <windows.h>
#include <d3d10.h>
#include <IRenderer.h>
#include <map>

namespace
{
enum Kind { K_Buffer, K_Texture1, K_Texture2, K_Texture3, K_ShaderView, K_TargetView, K_DepthView, K_Layout, K_Vertex, K_Geometry, K_GeometryOut, K_Pixel, K_Blend, K_Depth, K_Raster, K_Sampler, K_Query, K_Predicate, K_Counter };
const char* const kNames[] = { "buffer", "texture 1D", "texture 2D", "texture 3D", "texture view", "target view", "depth view", "input layout", "vertex shader", "geometry shader", "geometry shader, stream out", "pixel shader",
    "blend state", "depth state", "raster state", "sampler state", "query", "predicate", "counter" };
const GUID kTag = { 0x6f0d1c52, 0x3a7e, 0x4b19, { 0x9c, 0x44, 0x21, 0x5e, 0x8d, 0x70, 0xb3, 0x16 } };
const int kDeep = 6;

typedef USHORT (WINAPI* Capture)(ULONG, ULONG, PVOID*, PULONG);
Capture g_capture = nullptr;   // RtlCaptureStackBackTrace; the SDK's settings hide it from the headers
CRITICAL_SECTION g_lock;
bool g_tracing = false;
int g_era = 0;
struct Tag* g_first = nullptr;

// Direct3D holds it as the object's private data and lets go of it when the object is taken down.
struct Tag : public IUnknown
{
    LONG refs = 1;
    Kind kind;
    unsigned detail = 0;   // a buffer's usage and binding
    double bytes = 0;
    int era = 0;
    void* callers[kDeep] = {};
    ID3D10DeviceChild* object = nullptr;
    Tag* before = nullptr;
    Tag* after = nullptr;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != __uuidof(IUnknown)) return E_NOINTERFACE;
        *out = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const LONG left = InterlockedDecrement(&refs);
        if (left) return left;
        EnterCriticalSection(&g_lock);
        if (before) before->after = after; else if (g_first == this) g_first = after;
        if (after) after->before = before;
        LeaveCriticalSection(&g_lock);
        delete this;
        return 0;
    }
};

void Note(Kind kind, ID3D10DeviceChild* object, double bytes)
{
    // The same state asked for twice is the same object: its note is from the first time.
    IUnknown* had = nullptr;
    UINT size = sizeof(had);
    if (SUCCEEDED(object->GetPrivateData(kTag, &size, &had)) && had) { had->Release(); return; }
    Tag* tag = new Tag;
    tag->kind = kind;
    tag->bytes = bytes;
    tag->object = object;
    if (kind == K_Buffer)
    {
        D3D10_BUFFER_DESC buffer;
        static_cast<ID3D10Buffer*>(object)->GetDesc(&buffer);
        tag->bytes = buffer.ByteWidth;
        tag->detail = unsigned(buffer.Usage) << 8 | buffer.BindFlags;
    }
    if (g_capture) g_capture(2, kDeep, tag->callers, nullptr);
    EnterCriticalSection(&g_lock);
    tag->era = g_era;
    tag->after = g_first;
    if (g_first) g_first->before = tag;
    g_first = tag;
    LeaveCriticalSection(&g_lock);
    object->SetPrivateDataInterface(kTag, tag);
    tag->Release();   // now the object alone holds it
}

// How long the code of a shader is, from what it is made with.
double Length(...) { return 0; }
double Length(const void*, SIZE_T bytes) { return double(bytes); }

template<Kind kind, class T, class... A> struct Hook
{
    typedef HRESULT (STDMETHODCALLTYPE* Make)(ID3D10Device*, A..., T**);
    static Make s_old;
    static __declspec(noinline) HRESULT STDMETHODCALLTYPE Call(ID3D10Device* device, A... a, T** out)
    {
        const HRESULT result = s_old(device, a..., out);
        if (result == S_OK && out && *out && g_tracing) Note(kind, *out, Length(a...));
        return result;
    }
    static bool Set(void** table, int slot)
    {
        DWORD protection;
        if (!VirtualProtect(&table[slot], sizeof(void*), PAGE_READWRITE, &protection)) return false;
        s_old = reinterpret_cast<Make>(table[slot]);
        InterlockedExchangePointer(&table[slot], reinterpret_cast<void*>(&Call));
        VirtualProtect(&table[slot], sizeof(void*), protection, &protection);
        return true;
    }
};
template<Kind kind, class T, class... A> typename Hook<kind, T, A...>::Make Hook<kind, T, A...>::s_old = nullptr;

ID3D10Device* AsDevice(void* candidate)
{
    ID3D10Device* device = nullptr;
    __try { if (candidate && SUCCEEDED(static_cast<IUnknown*>(candidate)->QueryInterface(__uuidof(ID3D10Device), reinterpret_cast<void**>(&device)))) return device; }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}
void* Behind(void* place)
{
    void* value = nullptr;
    SIZE_T read = 0;
    return place && ReadProcessMemory(GetCurrentProcess(), place, &value, sizeof(value), &read) ? value : nullptr;
}

string Where(void* address)
{
    HMODULE module = nullptr;
    char path[MAX_PATH] = "";
    string text;
    if (!address) return text;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<const char*>(address), &module) || !GetModuleFileNameA(module, path, sizeof(path))) return "?";
    const char* name = strrchr(path, '\\');
    text.Format("%s+%llx", name ? name + 1 : path, (unsigned long long)(static_cast<const char*>(address) - reinterpret_cast<const char*>(module)));
    return text;
}
struct Sum { int count = 0; double bytes = 0; };
}

void SplitTest::TraceObjects()
{
    if (!Enabled() || g_tracing || !gEnv->bClient || gEnv->bServer || !gEnv->pRenderer) return;
    void* given = gEnv->pRenderer->EF_Query(EFQ_D3DDevice);
    ID3D10Device* device = AsDevice(given);
    if (!device) device = AsDevice(Behind(given));
    if (!device) { CryLogAlways("[SplitTest] TRACE no Direct3D 10 device"); return; }
    InitializeCriticalSection(&g_lock);
    g_capture = reinterpret_cast<Capture>(GetProcAddress(GetModuleHandleA("ntdll.dll"), "RtlCaptureStackBackTrace"));
    void** table = *reinterpret_cast<void***>(device);
    // The slots are those of ID3D10DeviceVtbl in d3d10.h.
    bool good = Hook<K_Buffer, ID3D10Buffer, const D3D10_BUFFER_DESC*, const D3D10_SUBRESOURCE_DATA*>::Set(table, 71);
    good &= Hook<K_Texture1, ID3D10Texture1D, const D3D10_TEXTURE1D_DESC*, const D3D10_SUBRESOURCE_DATA*>::Set(table, 72);
    good &= Hook<K_Texture2, ID3D10Texture2D, const D3D10_TEXTURE2D_DESC*, const D3D10_SUBRESOURCE_DATA*>::Set(table, 73);
    good &= Hook<K_Texture3, ID3D10Texture3D, const D3D10_TEXTURE3D_DESC*, const D3D10_SUBRESOURCE_DATA*>::Set(table, 74);
    good &= Hook<K_ShaderView, ID3D10ShaderResourceView, ID3D10Resource*, const D3D10_SHADER_RESOURCE_VIEW_DESC*>::Set(table, 75);
    good &= Hook<K_TargetView, ID3D10RenderTargetView, ID3D10Resource*, const D3D10_RENDER_TARGET_VIEW_DESC*>::Set(table, 76);
    good &= Hook<K_DepthView, ID3D10DepthStencilView, ID3D10Resource*, const D3D10_DEPTH_STENCIL_VIEW_DESC*>::Set(table, 77);
    good &= Hook<K_Layout, ID3D10InputLayout, const D3D10_INPUT_ELEMENT_DESC*, UINT, const void*, SIZE_T>::Set(table, 78);
    good &= Hook<K_Vertex, ID3D10VertexShader, const void*, SIZE_T>::Set(table, 79);
    good &= Hook<K_Geometry, ID3D10GeometryShader, const void*, SIZE_T>::Set(table, 80);
    good &= Hook<K_GeometryOut, ID3D10GeometryShader, const void*, SIZE_T, const D3D10_SO_DECLARATION_ENTRY*, UINT, UINT>::Set(table, 81);
    good &= Hook<K_Pixel, ID3D10PixelShader, const void*, SIZE_T>::Set(table, 82);
    good &= Hook<K_Blend, ID3D10BlendState, const D3D10_BLEND_DESC*>::Set(table, 83);
    good &= Hook<K_Depth, ID3D10DepthStencilState, const D3D10_DEPTH_STENCIL_DESC*>::Set(table, 84);
    good &= Hook<K_Raster, ID3D10RasterizerState, const D3D10_RASTERIZER_DESC*>::Set(table, 85);
    good &= Hook<K_Sampler, ID3D10SamplerState, const D3D10_SAMPLER_DESC*>::Set(table, 86);
    good &= Hook<K_Query, ID3D10Query, const D3D10_QUERY_DESC*>::Set(table, 87);
    good &= Hook<K_Predicate, ID3D10Predicate, const D3D10_QUERY_DESC*>::Set(table, 88);
    good &= Hook<K_Counter, ID3D10Counter, const D3D10_COUNTER_DESC*>::Set(table, 89);
    device->Release();
    g_tracing = true;
    CryLogAlways("[SplitTest] TRACE Direct3D objects are noted from now on, whole=%d", good ? 1 : 0);
}

void SplitTest::WriteObjects(FILE* file)
{
    if (!g_tracing) return;
    // First copied: no memory may be asked for, and Direct3D not be spoken to, while the notes are held.
    struct Copy { Kind kind; unsigned detail; double bytes; int era; void* callers[kDeep]; };
    int count = 0;
    EnterCriticalSection(&g_lock);
    for (Tag* tag = g_first; tag; tag = tag->after) ++count;
    LeaveCriticalSection(&g_lock);
    const int room = count + 4096;
    Copy* all = new Copy[room];
    count = 0;
    EnterCriticalSection(&g_lock);
    for (Tag* tag = g_first; tag && count < room; tag = tag->after)
    {
        Copy& one = all[count++];
        one.kind = tag->kind; one.detail = tag->detail; one.bytes = tag->bytes; one.era = tag->era;
        memcpy(one.callers, tag->callers, sizeof(one.callers));
    }
    const int era = g_era++;
    LeaveCriticalSection(&g_lock);
    std::map<void*, string> places;
    std::map<string, Sum> sums[2];
    for (int i = 0; i < count; ++i)
    {
        string name = kNames[all[i].kind], part;
        if (all[i].kind == K_Buffer) { part.Format(" usage%u bind%u", all[i].detail >> 8, all[i].detail & 255); name += part; }
        for (void* caller : all[i].callers)
        {
            if (!caller) break;
            auto known = places.find(caller);
            if (known == places.end()) known = places.insert(std::make_pair(caller, Where(caller))).first;
            name += " < " + known->second;
        }
        for (int old = 0; old < 2; ++old)
            if (!old || all[i].era < era) { Sum& sum = sums[old][name]; ++sum.count; sum.bytes += all[i].bytes; }
    }
    delete[] all;
    for (int old = 0; old < 2; ++old)
        for (const auto& sum : sums[old]) fprintf(file, "%s;%s;%d;%.0f\n", old ? "d3dold" : "d3d", sum.first.c_str(), sum.second.count, sum.second.bytes);
    CryLogAlways("[SplitTest] TRACE objects=%d", count);
}
