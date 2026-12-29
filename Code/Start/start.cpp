// Lets the game's own Crysis.exe (Steam's PLAY button) open the split-screen co-op, with nothing but
// files copied into the Crysis folder: no file of the game and no setting of Steam is changed.
//
// CrySystem.dll uses avifil32.dll of Windows, and Windows looks for it beside the game first. This one
// passes every function on to the real one. In Crysis.exe it also takes the first call the program makes
// after loading CrySystem.dll (GetProcAddress): nothing of the game is on the screen yet, and unlike in
// DllMain other libraries and programs can be used. There it runs the launcher and waits:
//   exit code 0 or 11: played, or the launcher has shown what is wrong -> this Crysis.exe ends
//   exit code 10:      the player wants the normal game                -> it goes on as if nothing had been
// Anything unexpected also goes on to the normal game. What happened stands in Start.log.
#include <windows.h>
#include <shlobj.h>
#include <string>

enum
{
#define NAME(name) Index_##name,
#include "names.inc"
#undef NAME
    Count
};
extern "C" { FARPROC Real[Count]; }
static const char* const Names[Count] =
{
#define NAME(name) #name,
#include "names.inc"
#undef NAME
};
#ifdef _M_IX86
#define NAME(name) extern "C" __declspec(naked) void Pass_##name() { __asm jmp dword ptr [Real + Index_##name * 4] }
#include "names.inc"
#undef NAME
#endif

typedef FARPROC (WINAPI *GetProcAddressFunction)(HMODULE, LPCSTR);
static GetProcAddressFunction* s_slot = nullptr;
static GetProcAddressFunction s_original = nullptr;
static bool s_first = true;

static std::wstring PathOf(HMODULE module)
{
    wchar_t path[MAX_PATH * 4] = L"";
    GetModuleFileNameW(module, path, MAX_PATH * 4 - 1);
    return path;
}
static std::wstring Parent(const std::wstring& path) { const size_t cut = path.find_last_of(L"\\/"); return cut == std::wstring::npos ? L"" : path.substr(0, cut); }
static bool Exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

static void Log(const std::wstring& line, bool fresh = false)
{
    wchar_t documents[MAX_PATH] = L"";
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, documents))) return;
    const std::wstring folder = std::wstring(documents) + L"\\My Games\\Crysis SplitScreen";
    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    const HANDLE file = CreateFileW((folder + L"\\Start.log").c_str(), fresh ? GENERIC_WRITE : FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
        fresh ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t time[16];
    wsprintfW(time, L"%02d:%02d:%02d ", now.wHour, now.wMinute, now.wSecond);
    const std::wstring text = time + line + L"\r\n";
    char bytes[4096];
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), bytes, sizeof(bytes), nullptr, nullptr);
    DWORD written = 0;
    WriteFile(file, bytes, DWORD(size), &written, nullptr);
    CloseHandle(file);
}

// Started for something special (another mod, a server, a level), not by a plain PLAY.
static bool SpecialCommandLine()
{
    int count = 0;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return false;
    static const wchar_t* const words[] = { L"-mod", L"-normal", L"-dedicated", L"-load", L"-editor", L"+connect", L"+map" };
    bool special = false;
    for (int i = 1; i < count; ++i)
        for (const wchar_t* word : words)
            if (!lstrcmpiW(args[i], word)) special = true;
    LocalFree(args);
    return special;
}

// True = this Crysis.exe goes on and becomes the normal game.
static bool NormalGame()
{
    const std::wstring host = PathOf(nullptr);
    Log(L"Started: " + std::wstring(GetCommandLineW()), true);
    const std::wstring root = Parent(Parent(host));
    const std::wstring script = root + L"\\Mods\\CrysisCoop\\SplitScreen\\Play-SplitScreen.ps1";
    if (!Exists(script)) { Log(L"Normal game: the co-op mod is not there."); return true; }
    if (SpecialCommandLine()) { Log(L"Normal game: asked for on the command line."); return true; }
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) { Log(L"Normal game: SHIFT is held."); return true; }

    wchar_t windows[MAX_PATH] = L"";
    GetWindowsDirectoryW(windows, MAX_PATH);
    // The 32-bit game sees the 64-bit PowerShell under Sysnative only.
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    const std::wstring shell = std::wstring(windows) + (wow ? L"\\Sysnative" : L"\\System32") + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring command = L"\"" + shell + L"\" -NoProfile -ExecutionPolicy Bypass -File \"" + script + L"\" -Steam -FromGame";
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(shell.c_str(), &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, root.c_str(), &startup, &process))
    {
        Log(L"Normal game: the launcher did not start, error " + std::to_wstring(GetLastError()) + L".");
        return true;
    }
    AllowSetForegroundWindow(process.dwProcessId);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Log(L"The launcher ended with " + std::to_wstring(code) + L".");
    if (code == 0 || code == 11) return false;
    if (code != 10)
        MessageBoxW(nullptr, L"The split-screen co-op could not start, so the normal Crysis starts now.\n\nDetails: Documents\\My Games\\Crysis SplitScreen\\Launcher.log",
            L"Crysis split-screen co-op", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    return true;
}

static void SetSlot(GetProcAddressFunction value)
{
    DWORD before = 0;
    if (!VirtualProtect(s_slot, sizeof(*s_slot), PAGE_READWRITE, &before)) return;
    *s_slot = value;
    VirtualProtect(s_slot, sizeof(*s_slot), before, &before);
}

static FARPROC WINAPI FirstGetProcAddress(HMODULE module, LPCSTR name)
{
    if (s_first)
    {
        s_first = false;
        SetSlot(s_original);
        if (!NormalGame()) TerminateProcess(GetCurrentProcess(), 0);
    }
    return s_original(module, name);
}

// The place in the program's import table where it looks up GetProcAddress.
static GetProcAddressFunction* FindSlot()
{
    BYTE* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress) return nullptr;
    const FARPROC wanted = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcAddress");
    for (auto* library = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress); library->Name; ++library)
    {
        if (lstrcmpiA(reinterpret_cast<const char*>(base + library->Name), "kernel32.dll")) continue;
        auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + library->FirstThunk);
        auto* name = library->OriginalFirstThunk ? reinterpret_cast<const IMAGE_THUNK_DATA*>(base + library->OriginalFirstThunk) : nullptr;
        for (; slot->u1.Function; ++slot)
        {
            bool found = reinterpret_cast<FARPROC>(slot->u1.Function) == wanted;
            if (!found && name && name->u1.AddressOfData && !IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
                found = !lstrcmpA(reinterpret_cast<const char*>(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData)->Name), "GetProcAddress");
            if (found) return reinterpret_cast<GetProcAddressFunction*>(&slot->u1.Function);
            if (name) ++name;
        }
    }
    return nullptr;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID)
{
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    const HMODULE real = LoadLibraryW((std::wstring(system) + L"\\avifil32.dll").c_str());
    if (!real) return FALSE;
    for (int i = 0; i < Count; ++i) Real[i] = GetProcAddress(real, Names[i]);

    // Only the game itself: not the windows and the server of the co-op, the dedicated server or the editor.
    const std::wstring host = PathOf(nullptr);
    const std::wstring name = host.substr(Parent(host).size() + 1);
    if (lstrcmpiW(name.c_str(), L"Crysis.exe") && lstrcmpiW(name.c_str(), L"Crysis64.exe")) return TRUE;
    s_slot = FindSlot();
    if (!s_slot) { Log(L"Normal game: " + name + L" has no import to use.", true); return TRUE; }
    s_original = *s_slot;
    SetSlot(&FirstGetProcAddress);
    return TRUE;
}
