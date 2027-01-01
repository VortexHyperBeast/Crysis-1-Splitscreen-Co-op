// Builds the co-op levels from the player's own Crysis files. The mod DLL runs
// it with --auto at every start; it returns at once (0) when the levels are up
// to date and 3 when it built them. The levels come from Crytek's Island and
// Village and stay on the player's computer.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>

#include <miniz.h>
#include <pugixml.hpp>
#include "../CoopLanguage.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
struct Failure : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

// Writing into the game folder needs administrator rights on some installations.
struct AccessDenied : Failure
{
    using Failure::Failure;
};

struct Cancelled {};

bool g_console = true;
bool g_progress = false;
HANDLE g_statusFile = INVALID_HANDLE_VALUE;
HANDLE g_cancelEvent = nullptr;

struct ProgressContext
{
    size_t step = 0;
    size_t total = 0;
    std::string map;
} g_progressCtx;

bool IsCancelled()
{
    return g_cancelEvent && WaitForSingleObject(g_cancelEvent, 0) == WAIT_OBJECT_0;
}

void EmitProgress(const std::string& line)
{
    if (!g_progress)
        return;
    std::string packet = line + "\n";
    std::fwrite(packet.data(), 1, packet.size(), stdout);
    std::fflush(stdout);
    if (g_statusFile != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        WriteFile(g_statusFile, packet.data(), DWORD(packet.size()), &written, nullptr);
    }
}

void EmitProgressStage(int stage, const char* key)
{
    if (!g_progress || g_progressCtx.total == 0)
        return;
    EmitProgress("MAP_STAGE " + std::to_string(g_progressCtx.step) + " " +
        std::to_string(g_progressCtx.total) + " " + g_progressCtx.map + " " +
        std::to_string(stage) + " " + key);
}

std::string SanitizeLine(const char* text)
{
    std::string out = text ? text : "";
    for (char& c : out)
        if (c == '\r' || c == '\n')
            c = ' ';
    return out;
}

void Print(const char* format, ...)
{
    if (!g_console)
        return;
    va_list args;
    va_start(args, format);
    std::vfprintf(stdout, format, args);
    va_end(args);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

std::string Utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    std::string result(WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), result.data(), int(result.size()), nullptr, nullptr);
    return result;
}

std::wstring Wide(const std::string& text)
{
    if (text.empty())
        return {};
    std::wstring result(MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), result.data(), int(result.size()));
    return result;
}

std::string Lower(std::string text)
{
    for (char& c : text)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return text;
}

// PowerShell compared these names without case; the generated levels depend on it.
bool Same(const char* a, const char* b)
{
    return _stricmp(a, b) == 0;
}

bool In(const char* value, std::initializer_list<const char*> list)
{
    for (const char* item : list)
        if (Same(value, item))
            return true;
    return false;
}

// A post effect on the local screen: every Image node (one per post effect
// parameter group, rain veil and drops included) and the CrysisFX ones. The
// headless server has no screen, so each belongs on the clients.
bool ScreenEffect(const char* nodeClass)
{
    return !_strnicmp(nodeClass, "Image:", 6) || !_strnicmp(nodeClass, "CrysisFX:PostFX", 15);
}

// Island's missionscript.lua binds an entity to a character's attachment, and its scenes
// call it from Game:ScriptCommand: Mission:AttachObject("character", "object", "attachment"),
// an empty object to let go. Reads the three names; a command that would not run in single
// player either (Island's malformed release of the Scout's grab) reads as none.
bool AttachObjectCommand(const std::string& command, std::array<std::string, 3>* names = nullptr)
{
    static const char Prefix[] = "Mission:AttachObject(";
    size_t at = command.find_first_not_of(" \t\r\n");
    if (at == std::string::npos || command.compare(at, sizeof(Prefix) - 1, Prefix) != 0)
        return false;
    at += sizeof(Prefix) - 1;
    std::array<std::string, 3> read;
    for (size_t i = 0; i < read.size(); ++i)
    {
        at = command.find_first_not_of(" \t", at);
        if (at == std::string::npos || (command[at] != '"' && command[at] != '\''))
            return false;
        const size_t end = command.find(command[at], at + 1);
        if (end == std::string::npos)
            return false;
        read[i] = command.substr(at + 1, end - at - 1);
        at = command.find_first_not_of(" \t", end + 1);
        if (at == std::string::npos || command[at] != (i + 1 < read.size() ? ',' : ')'))
            return false;
        ++at;
    }
    at = command.find_first_not_of(" \t\r\n;", at);
    if (at != std::string::npos || read[0].empty() || read[2].empty())
        return false;
    if (names)
        *names = read;
    return true;
}

// Purely visual and audible entities that live on the clients.
const std::initializer_list<const char*> ClientEntities = {"entity:ParticleEffect", "entity:Light", "entity:VolumeObject",
    "entity:Cloud", "entity:FogVolume", "entity:SoundEventSpot", "entity:AmbientVolume", "entity:RandomSoundVolume",
    "entity:WindArea", "entity:MissionObjective", "entity:InteractiveEntity", "entity:MusicThemeSelector",
    "entity:MusicMoodSelector", "entity:MusicPlayPattern", "entity:MusicEndTheme", "entity:MusicLogicTrigger", "entity:Lightning"};

// Gravity areas (Core's zero-G): the server's physics needs them for AI and objects,
// each client's for its own player. Their events run in both places.
const std::initializer_list<const char*> PhysicsAreas = {"entity:GravitySphere", "entity:GravityBox", "entity:GravityValve",
    "entity:AreaBezierVolume"};

// An AnimObject's own animation events: the headless server has no animation, so the
// clients play them (its Hide/UnHide stay with the server's visibility).
const std::initializer_list<const char*> ClientAnimationEvents = {"StartAnimation", "StopAnimation", "ResetAnimation"};

// Doors: opened or closed by flowgraph triggers; headless server has no animation,
// so clients must play the open/close animations and activate portals. An
// AdvancedDoor is a server-run physics door whose state and body reach the clients.
const std::initializer_list<const char*> ClientDoorEntities = {"entity:AnimDoor"};
const std::initializer_list<const char*> ClientDoorEvents = {"Open", "Close", "Lock", "Unlock"};

// Flow logic that a scene graph's client-only copy runs along with its trigger.
const std::initializer_list<const char*> SceneLogic = {"Start", "Logic:Any", "Logic:Once", "Time:Delay",
    "Interpol:Float", "Interpol:Color", "Math:Div", "Math:Mul", "Math:ToBoolean"};

std::string Format(double value)
{
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed);
    return std::string(buffer, result.ptr);
}

double Parse(std::string text)
{
    while (!text.empty() && text.front() == ' ')
        text.erase(text.begin());
    while (!text.empty() && text.back() == ' ')
        text.pop_back();
    if (!text.empty() && text.front() == '+')
        text.erase(text.begin());
    double value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || result.ec != std::errc() || result.ptr != text.data() + text.size())
        throw Failure("Sayı okunamadı: " + text);
    return value;
}

std::vector<std::string> Split(const std::string& text, char separator)
{
    std::vector<std::string> parts;
    size_t start = 0;
    for (size_t end; (end = text.find(separator, start)) != std::string::npos; start = end + 1)
        parts.push_back(text.substr(start, end - start));
    parts.push_back(text.substr(start));
    return parts;
}

// Players three and four start beside the first two.
std::string PlayerOffset(const std::string& pos, int player)
{
    if (player <= 2) return pos;
    const std::vector<std::string> parts = Split(pos, ',');
    if (parts.size() < 3)
        throw Failure("Konum okunamadı: " + pos);
    return Format(Parse(parts[0]) + 2.5) + "," + Format(Parse(parts[1]) + 2.5) + "," + parts[2];
}

// Files ------------------------------------------------------------------------

bool Exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

[[noreturn]] void FileFailure(const char* what, const std::wstring& path)
{
    const DWORD error = GetLastError();
    const std::string message = std::string(what) + ": " + Utf8(path) + " (" + std::to_string(error) + ")";
    if (error == ERROR_ACCESS_DENIED)
        throw AccessDenied(message);
    throw Failure(message);
}

void MakeDirs(const std::wstring& path)
{
    if (Exists(path))
        return;
    const size_t slash = path.find_last_of(L'\\');
    if (slash != std::wstring::npos)
        MakeDirs(path.substr(0, slash));
    if (!CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        FileFailure("Klasör oluşturulamadı", path);
}

void WriteFile(const std::wstring& path, const std::string& data)
{
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        FileFailure("Dosya yazılamadı", path);
    DWORD written = 0;
    const BOOL ok = ::WriteFile(file, data.data(), DWORD(data.size()), &written, nullptr);
    CloseHandle(file);
    if (!ok || written != data.size())
        FileFailure("Dosya yazılamadı", path);
}

std::string ReadFile(const std::wstring& path)
{
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    std::string data;
    char buffer[65536];
    DWORD read = 0;
    while (::ReadFile(file, buffer, sizeof(buffer), &read, nullptr) && read)
        data.append(buffer, read);
    CloseHandle(file);
    return data;
}

// Removes a folder this program made. Links inside it are removed, never followed.
void DeleteTree(const std::wstring& path)
{
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileW((path + L"\\*").c_str(), &found);
    if (search != INVALID_HANDLE_VALUE)
    {
        do
        {
            const std::wstring name = found.cFileName;
            if (name == L"." || name == L"..")
                continue;
            const std::wstring child = path + L"\\" + name;
            if (found.dwFileAttributes & FILE_ATTRIBUTE_READONLY)
                SetFileAttributesW(child.c_str(), found.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
            if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            {
                if (!DeleteFileW(child.c_str()))
                    FileFailure("Dosya silinemedi", child);
            }
            else if (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
            {
                if (!RemoveDirectoryW(child.c_str()))
                    FileFailure("Bağlantı silinemedi", child);
            }
            else
                DeleteTree(child);
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    if (!RemoveDirectoryW(path.c_str()))
        FileFailure("Klasör silinemedi", path);
}

std::string Sha256(const std::wstring& path)
{
    const std::string data = ReadFile(path);
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char digest[32] = {};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        throw Failure("SHA-256 kullanılamıyor.");
    BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
    BCryptHashData(hash, PUCHAR(data.data()), ULONG(data.size()), 0);
    BCryptFinishHash(hash, digest, sizeof(digest), 0);
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    std::string text;
    char hex[3];
    for (unsigned char byte : digest)
    {
        std::snprintf(hex, sizeof(hex), "%02X", byte);
        text += hex;
    }
    return text;
}

// Pak files --------------------------------------------------------------------

class ZipReader
{
public:
    explicit ZipReader(const std::wstring& path)
    {
        if (!Exists(path))
            throw Failure("Oyun dosyası bulunamadı: " + Utf8(path));
        if (!mz_zip_reader_init_file(&m_zip, Utf8(path).c_str(), 0))
            throw Failure("Oyun dosyası okunamadı: " + Utf8(path));
    }
    ~ZipReader() { mz_zip_reader_end(&m_zip); }
    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;

    mz_zip_archive* Get() { return &m_zip; }
    mz_uint Count() { return mz_zip_reader_get_num_files(&m_zip); }

    std::string Name(mz_uint index)
    {
        char name[1024];
        mz_zip_reader_get_filename(&m_zip, index, name, sizeof(name));
        return name;
    }

    mz_uint64 Size(mz_uint index)
    {
        mz_zip_archive_file_stat stat;
        if (!mz_zip_reader_file_stat(&m_zip, index, &stat))
            throw Failure("Arşiv kaydı okunamadı.");
        return stat.m_uncomp_size;
    }

    std::string Read(mz_uint index)
    {
        size_t size = 0;
        void* data = mz_zip_reader_extract_to_heap(&m_zip, index, &size, 0);
        if (!data)
            throw Failure("Arşivden okunamadı: " + Name(index));
        std::string text(static_cast<const char*>(data), size);
        mz_free(data);
        return text;
    }

    std::string Read(const char* name)
    {
        const int index = mz_zip_reader_locate_file(&m_zip, name, nullptr, MZ_ZIP_FLAG_CASE_SENSITIVE);
        if (index < 0)
            throw Failure(std::string("Arşivde bulunamadı: ") + name);
        return Read(mz_uint(index));
    }

    std::string Head(mz_uint index, size_t size)
    {
        std::string data(size, '\0');
        mz_zip_reader_extract_iter_state* state = mz_zip_reader_extract_iter_new(&m_zip, index, 0);
        if (!state)
            throw Failure("Arşivden okunamadı: " + Name(index));
        data.resize(mz_zip_reader_extract_iter_read(state, data.data(), size));
        mz_zip_reader_extract_iter_free(state);
        return data;
    }

private:
    mz_zip_archive m_zip = {};
};

// Copies the source level, replacing the named entries. The rest is copied
// without unpacking it.
void WriteLevelPak(ZipReader& source, const std::wstring& path, const std::map<std::string, std::string>& replaced)
{
    EmitProgressStage(2, "pack");
    mz_zip_archive zip = {};
    if (!mz_zip_writer_init_file(&zip, Utf8(path).c_str(), 0))
        FileFailure("Bölüm dosyası yazılamadı", path);
    bool ok = true;
    for (mz_uint index = 0; ok && index < source.Count(); ++index)
    {
        if (IsCancelled())
        {
            mz_zip_writer_end(&zip);
            throw Cancelled{};
        }
        const std::string name = source.Name(index);
        const auto replacement = replaced.find(Lower(name));
        if (replacement == replaced.end())
            ok = mz_zip_writer_add_from_zip_reader(&zip, source.Get(), index);
        else
        {
            // CryPak cannot read an entry whose sizes follow its data (bit 3),
            // which mz_zip_writer_add_mem always writes. Sizes go in the header.
            const std::string& data = replacement->second;
            const mz_file_read_func read = [](void* opaque, mz_uint64 offset, void* buffer, size_t size) -> size_t
            {
                const std::string& text = *static_cast<const std::string*>(opaque);
                size = std::min<size_t>(size, text.size() - static_cast<size_t>(offset));
                std::memcpy(buffer, text.data() + offset, size);
                return size;
            };
            ok = mz_zip_writer_add_read_buf_callback(&zip, name.c_str(), read, const_cast<std::string*>(&data), data.size(), nullptr, nullptr, 0,
                MZ_DEFAULT_LEVEL | MZ_ZIP_FLAG_WRITE_HEADER_SET_SIZE | MZ_ZIP_FLAG_ASCII_FILENAME, nullptr, 0, nullptr, 0);
        }
    }
    ok = ok && mz_zip_writer_finalize_archive(&zip);
    mz_zip_writer_end(&zip);
    if (!ok)
        throw Failure("Bölüm dosyası yazılamadı: " + Utf8(path));
}

// XML --------------------------------------------------------------------------

void Load(pugi::xml_document& document, const std::string& text, const std::string& what)
{
    const pugi::xml_parse_result result = document.load_buffer(text.data(), text.size(),
        pugi::parse_default | pugi::parse_declaration | pugi::parse_comments, pugi::encoding_auto);
    if (!result)
        throw Failure("XML okunamadı: " + what + " (" + result.description() + ")");
}

struct StringWriter : pugi::xml_writer
{
    std::string text;
    void write(const void* data, size_t size) override { text.append(static_cast<const char*>(data), size); }
};

std::string Save(const pugi::xml_document& document)
{
    StringWriter writer;
    document.save(writer, "  ", pugi::format_default, pugi::encoding_utf8);
    return writer.text;
}

std::string Attr(pugi::xml_node node, const char* name)
{
    return node.attribute(name).as_string();
}

void Set(pugi::xml_node node, const char* name, const std::string& value)
{
    pugi::xml_attribute attribute = node.attribute(name);
    if (!attribute)
        attribute = node.append_attribute(name);
    attribute.set_value(value.c_str());
}

// Levels lay a bounded area's floor right on the deck or ground (Reckoning's flight
// deck rain at 121), where the player stands within a centimetre of it. The server
// takes each player's height from the client's movement and holds it during
// cutscenes, a few centimetres lower, and the area then reports a Leave that the
// campaign never sees: the rain veil switches off. Floors lie metres apart, so
// half a metre lower never reaches the one below.
void LowerAreaFloor(pugi::xml_node entity)
{
    pugi::xml_node area = entity.child("Area");
    float x = 0, y = 0, z = 0;
    const float height = area.attribute("Height").as_float();
    if (!area || height <= 0 || std::sscanf(Attr(entity, "Pos").c_str(), "%f,%f,%f", &x, &y, &z) != 3)
        return;
    const float Drop = 0.5f;
    char text[96];
    std::snprintf(text, sizeof(text), "%.9g,%.9g,%.9g", x, y, z - Drop);
    Set(entity, "Pos", text);
    std::snprintf(text, sizeof(text), "%.9g", height + Drop);
    Set(area, "Height", text);
}

pugi::xml_node One(pugi::xml_node context, const std::string& path)
{
    return context.select_node(path.c_str()).node();
}

pugi::xml_node Need(pugi::xml_node context, const std::string& path)
{
    pugi::xml_node node = One(context, path);
    if (!node)
        throw Failure("Beklenen XML öğesi yok: " + path);
    return node;
}

std::vector<pugi::xml_node> All(pugi::xml_node context, const std::string& path)
{
    std::vector<pugi::xml_node> nodes;
    for (const pugi::xpath_node& found : context.select_nodes(path.c_str()))
        nodes.push_back(found.node());
    return nodes;
}

std::vector<pugi::xml_node> Elements(pugi::xml_node parent)
{
    std::vector<pugi::xml_node> nodes;
    for (pugi::xml_node child : parent.children())
        if (child.type() == pugi::node_element)
            nodes.push_back(child);
    return nodes;
}

void RemoveAll(pugi::xml_node node)
{
    while (node.first_child())
        node.remove_child(node.first_child());
    while (node.first_attribute())
        node.remove_attribute(node.first_attribute());
}

void RemoveEdges(pugi::xml_node graph, const std::string& edges, const std::string& id)
{
    for (pugi::xml_node edge : All(graph, edges + "[@nodeIn='" + id + "' or @nodeOut='" + id + "']"))
        edge.parent().remove_child(edge);
}

pugi::xml_node AddElement(pugi::xml_node parent, const char* name, std::initializer_list<std::pair<const char*, std::string>> attributes)
{
    pugi::xml_node node = parent.append_child(name);
    for (const auto& attribute : attributes)
        Set(node, attribute.first, attribute.second);
    return node;
}

// The co-op base: Island's terrain and navigation with three soldiers -----------

struct Level
{
    pugi::xml_document mission;
    pugi::xml_document levelInfo;
    pugi::xml_document levelData;
};

void BuildBase(ZipReader& island, bool isIsland, const std::string& map, Level& level)
{
    const std::string navigation = "netmission0.bai";
    const int nav = mz_zip_reader_locate_file(island.Get(), navigation.c_str(), nullptr, MZ_ZIP_FLAG_CASE_SENSITIVE);
    if (nav < 0 || island.Size(mz_uint(nav)) < 1000000)
        throw Failure("Island bölümünün yol haritası beklenen gibi değil.");
    for (mz_uint index = 0; index < island.Count(); ++index)
    {
        const std::string name = island.Name(index);
        if (Same(name.c_str(), "mission_mission0.xml"))
            Load(level.mission, island.Read(index), name);
        else if (Same(name.c_str(), "levelinfo.xml"))
            Load(level.levelInfo, island.Read(index), name);
        else if (Same(name.c_str(), "leveldata.xml"))
            Load(level.levelData, island.Read(index), name);
    }

    pugi::xml_node mission = level.mission.document_element();
    Set(mission, "Script", "");
    Set(mission, "MusicScript", "");
    pugi::xml_node objects = Need(mission, "Objects");
    // Copies held aside while the source objects are cleared.
    pugi::xml_document held;
    pugi::xml_node enemies = held.append_child("Enemies");
    for (const char* name : {"SandPit2", "SandPit3", "SandPit6"})
    {
        pugi::xml_node original = One(objects, std::string("Entity[@Name='") + name + "']");
        if (!original)
            throw Failure(std::string("Kaynak asker yok: ") + name);
        enemies.append_copy(original);
    }
    pugi::xml_node scenery = held.append_child("Scenery");
    pugi::xml_node entryArea, rally;
    if (isIsland)
    {
        // Retain Island's actual scenery and cover, not its SP actors,
        // vehicles, cinematics or local-player graphs.
        for (pugi::xml_node entity : Elements(objects))
        {
            const std::string pos = Attr(entity, "Pos");
            if (pos.empty())
                continue;
            std::vector<double> position;
            for (const std::string& part : Split(pos, ','))
                position.push_back(Parse(part));
            if (position.size() != 3 ||
                (position[0] - 1675) * (position[0] - 1675) + (position[1] - 2860) * (position[1] - 2860) > 16900)
                continue;
            if (In(Attr(entity, "EntityClass").c_str(), {"BasicEntity", "GeomEntity", "RigidBodyEx", "DestroyableObject",
                    "InteractiveEntity", "Light", "SimpleLight", "ParticleEffect", "AIAnchor", "SmartObject", "AdvancedDoor", "Rope",
                    "RopeEntity", "AmbientVolume", "FogVolume", "SoundEventSpot", "RandomSoundVolume", "ReverbVolume", "Cloud",
                    "VolumeObject"}))
            {
                pugi::xml_node copy = scenery.append_copy(entity);
                copy.remove_attribute("Layer");
                copy.remove_attribute("MinSpec");
                for (pugi::xml_node graph : All(copy, "FlowGraph"))
                    copy.remove_child(graph);
            }
        }
        entryArea = held.append_copy(Need(objects, "Entity[@Name='Binoculars2' and @EntityClass='AreaShape']"));
        Set(entryArea, "Name", "CoopIslandEntry");
        entryArea.remove_attribute("Layer");
        RemoveAll(Need(entryArea, "Area/Entities"));
        rally = held.append_copy(Need(objects, "Entity[@Name='MissionObjective06']"));
        Set(rally, "Name", "CoopIslandRally");
        Set(rally, "EntityClass", "TagPoint");
        rally.remove_attribute("Layer");
    }
    RemoveAll(objects);
    for (pugi::xml_node entity : Elements(scenery))
        objects.append_copy(entity);
    if (isIsland)
    {
        objects.append_copy(entryArea);
        pugi::xml_node rallyCopy = objects.append_copy(rally);
        while (rallyCopy.first_child())
            rallyCopy.remove_child(rallyCopy.first_child());
        AddElement(objects, "Entity", {{"Name", "CoopIslandEntryTarget"}, {"EntityClass", "TagPoint"}, {"EntityId", "5300"},
            {"Pos", "1659.4651,2823.5691,112.54695"}});
    }
    std::vector<pugi::xml_node> placed;
    int index = 0;
    for (pugi::xml_node source : Elements(enemies))
    {
        ++index;
        pugi::xml_node enemy = objects.append_copy(source);
        Set(enemy, "Name", "CoopEnemy" + std::to_string(index));
        Set(enemy, "EntityId", std::to_string(5000 + index));
        enemy.remove_attribute("EntityGuid");
        enemy.remove_attribute("Layer");
        pugi::xml_node properties = Need(enemy, "Properties2");
        Set(properties, "bAutoDisable", "0");
        Set(properties, "groupid", "9001");
        placed.push_back(enemy);
    }
    // One spawn per player, up to four. Navigation/ray-validated positions from
    // the combat probe; the old spawns were behind terrain and hid the players.
    // The game moves a blocked point onto nearby free ground.
    static const char* const spawns[] = {"1675.719,2883.563,101.115", "1671.719,2887.563,101.115",
        "1675.719,2887.563,101.115", "1671.719,2883.563,101.115"};
    for (int spawn = 1; spawn <= 4; ++spawn)
    {
        pugi::xml_node entity = AddElement(objects, "Entity", {{"Name", "CoopSpawn" + std::to_string(spawn)},
            {"EntityClass", "SpawnPoint"}, {"EntityId", std::to_string(5100 + spawn)}, {"Pos", spawns[spawn - 1]}});
        AddElement(entity, "Properties", {{"bEnabled", spawn <= 2 ? "1" : "0"}, {"teamName", ""}});
    }
    for (int spawn = 1; spawn <= 4; ++spawn)
    {
        // Existing navigable enemy origins, used only after all three enemies
        // are dead. Disabled for ordinary MP spawns.
        const std::string pos = isIsland ? (spawn % 2 ? "1672.356,2857.647,101.14567" : "1675.2052,2864.657,101.061")
                                         : Attr(placed[((spawn - 1) % 2) * 2], "Pos");
        pugi::xml_node entity = AddElement(objects, "Entity", {{"Name", "CoopCheckpoint" + std::to_string(spawn)},
            {"EntityClass", "SpawnPoint"}, {"EntityId", std::to_string(5200 + spawn)}, {"Pos", PlayerOffset(pos, spawn)}});
        AddElement(entity, "Properties", {{"bEnabled", "0"}, {"teamName", ""}});
    }

    Set(level.levelInfo.document_element(), "Name", map);
    pugi::xml_node levelData = level.levelData.document_element();
    Set(Need(levelData, "LevelInfo"), "Name", map);
    for (pugi::xml_node node : All(levelData, "MusicLibrary|GameTokensLibraryReferences"))
        node.parent().remove_child(node);
}

std::map<std::string, std::string> LevelXml(const Level& level)
{
    return {{"mission_mission0.xml", Save(level.mission)}, {"leveldata.xml", Save(level.levelData)},
        {"levelinfo.xml", Save(level.levelInfo)}};
}


// The campaign opening on the co-op base -----------------------------------------

struct IntroScripts
{
    std::string switchScript;
    std::string interactiveScript;
    std::string reinforcementScript;
    std::string mineScript;
    std::map<std::string, std::string> usableScripts;
};

void Replace(std::string& text, const std::string& from, const std::string& to, const char* what)
{
    const size_t first = text.find(from);
    if (first == std::string::npos || text.find(from, first + 1) != std::string::npos)
        throw Failure(std::string("Beklenmeyen ") + what);
    text.replace(first, from.size(), to);
}

std::string ReadScript(ZipReader& gameData, const char* name)
{
    std::string text = gameData.Read(name);
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0)
        text.erase(0, 3);
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

IntroScripts PatchScripts(ZipReader& gameData, const std::wstring& zpatch)
{
    IntroScripts scripts;
    // A use-button ProximityTrigger (Relic's dome keypad, Recovery's radio)
    // locks the local player's interactor and fires on that player's press.
    // The headless server has no local player and clients run no level graphs:
    // the client submits its press like other campaign uses, and the server
    // fires its own trigger for that player and shares whether it is usable.
    std::string& proximity = scripts.usableScripts["Scripts/Entities/Triggers/ProximityTrigger.lua"];
    proximity = ReadScript(gameData, "Scripts/Entities/Triggers/ProximityTrigger.lua");
    Replace(proximity, "\t\t\tif (self.Properties.bActivateWithUseButton~=0) then\n\t\t\t\tself.Who = entity;",
        "\t\t\tif (self.Properties.bActivateWithUseButton~=0) then\n"
        "\t\t\t\tlocal mp = System.IsMultiplayer();\n"
        "\t\t\t\tif (mp and mp~=0 and entity~=g_localActor) then return end\n"
        "\t\t\t\tif (mp and mp~=0 and self:CoopCanUse()==0) then\n"
        "\t\t\t\t\tSystem.LogAlways(\"[CrysisCoop] USE trigger name=\"..self:GetName()..\" waiting=1\");\n"
        "\t\t\t\t\tself.coopWaiting = entity;\n"
        "\t\t\t\t\tself:Activate(1);\n"
        "\t\t\t\t\treturn;\n"
        "\t\t\t\tend\n"
        "\t\t\t\tself.Who = entity;", "ProximityTrigger EnterUse");
    // Set by the generator on triggers that shut the way behind the player.
    Replace(proximity, "\t\tbOnlyOneEntity = 0,\n", "\t\tbOnlyOneEntity = 0,\n\t\tbCoopTeam = 0,\n", "ProximityTrigger Team");
    // A client's copy follows the server's usable state, not its own graph.
    Replace(proximity, "\tif(self.Properties.bEnabled==1)then\n\t\tself:GotoState( \"Empty\" );",
        "\tif(self.Properties.bEnabled==1 or (self:CoopRemote() and self.Properties.bActivateWithUseButton~=0))then\n\t\tself:GotoState( \"Empty\" );",
        "ProximityTrigger Reset");
    // A save point the trigger leads to is where this player stands, as for an AreaTrigger.
    Replace(proximity, "\tBroadcastEvent( self,\"Enter\" );\nend",
        "\tself:CoopSyncUse();\n"
        "\tlocal who = self.Who;\n"
        "\tif (g_gameRules and CryAction.IsServer() and who and who.actor and who.actor:IsPlayer()) then g_gameRules.coopLastEnter = who.id; end\n"
        "\tBroadcastEvent( self,\"Enter\" );\nend", "ProximityTrigger Enter");
    Replace(proximity, "\t\tself.Who.actor:SetExtensionParams( \"Interactor\", {locker = self.id, lockId = self.id, lockIdx = 1} )\n\tend,",
        "\t\tself.Who.actor:SetExtensionParams( \"Interactor\", {locker = self.id, lockId = self.id, lockIdx = 1} )\n"
        "\t\tif (self:CoopRemote()) then self:Activate(1); end\n"
        "\tend,\n"
        "\t-- Another player used it, or the graph disabled it, on the server.\n"
        "\tOnUpdate = function( self )\n"
        "\t\tif (self:CoopRemote() and self:CoopCanUse()==0) then self:GotoState( \"Empty\" ); end\n"
        "\tend,", "ProximityTrigger OccupiedUse");
    Replace(proximity, "\t\treturn self.Properties.TextInstruction or \"<unset TextInstruction>\"",
        "\t\tlocal text = self.Properties.TextInstruction;\n"
        "\t\tlocal mp = System.IsMultiplayer();\n"
        "\t\t-- Multiplayer HUD hides an empty use message.\n"
        "\t\tif (mp and mp~=0 and EmptyString(text)) then return \"@pick_object\" end\n"
        "\t\treturn text or \"<unset TextInstruction>\"", "ProximityTrigger Message");
    Replace(proximity, "ProximityTrigger.FlowEvents =", R"lua(-- CrysisCoop: matches Code/CoopRules.cpp.
local COOP_USABLE_KEY = 32030;

function ProximityTrigger:CoopRemote()
	local mp = System.IsMultiplayer();
	return mp and mp~=0 and not CryAction.IsServer();
end

-- Usable until it fires (once, or until left) or the graph disables it.
function ProximityTrigger:CoopCanUse()
	if (self.Properties.bActivateWithUseButton==0) then return 0 end
	if (self:CoopRemote()) then
		local usable = g_gameRules and g_gameRules.game:GetSynchedEntityValue(self.id, COOP_USABLE_KEY);
		if (usable==nil) then usable = self.Properties.bEnabled end
		return usable==1 and 2 or 0;
	end
	local state = self:GetState();
	if (state=="Inactive" or state=="Occupied" or (self.Properties.bTriggerOnce==1 and self.bTriggered==1)) then return 0 end
	return 2;
end

function ProximityTrigger:CoopSyncUse()
	local mp = System.IsMultiplayer();
	if (mp and mp~=0 and CryAction.IsServer() and g_gameRules and self.Properties.bActivateWithUseButton~=0) then
		g_gameRules.game:SetSynchedEntityValue(self.id, COOP_USABLE_KEY, self:CoopCanUse()>0 and 1 or 0);
	end
end

-- On the server a spectator (the start hold's view) or a dead player is not in
-- the level, so it does not trigger.
function ProximityTrigger:CoopAbsent(entity)
	local actor = entity and entity.actor;
	return actor ~= nil and actor:IsPlayer() and (actor:GetSpectatorMode() ~= 0 or actor:GetHealth() <= 0);
end

-- Whether a player entering now waits: absent, or the trigger shuts the way
-- behind the player (bCoopTeam) and a living team mate has not reached it yet.
function ProximityTrigger:CoopHolds(entity)
	local mp = System.IsMultiplayer();
	if (not (mp and mp~=0 and CryAction.IsServer()) or not (entity.actor and entity.actor:IsPlayer())) then return false end
	if (self:CoopAbsent(entity)) then return true end
	if (self.Properties.bCoopTeam ~= 1) then return false end
	for _,player in ipairs(System.GetEntitiesByClass("Player") or {}) do
		if (player.id ~= entity.id and not self:CoopAbsent(player) and not (self.coopPending and self.coopPending[player.id])) then
			return true;
		end
	end
	return false;
end

local coopEmptyEnter = ProximityTrigger.Empty.OnEnterArea;
ProximityTrigger.Empty.OnEnterArea = function(self, entity, areaId)
	if (self:CoopHolds(entity)) then
		self.coopPending = self.coopPending or {};
		if (not self.coopPending[entity.id]) then
			System.LogAlways("[CrysisCoop] FLOW trigger waits name="..self:GetName().." player="..entity:GetName().." team="..self.Properties.bCoopTeam);
		end
		self.coopPending[entity.id] = true;
		self:Activate(1);
		return;
	end
	coopEmptyEnter(self, entity, areaId);
end

for _,name in ipairs({"Inactive", "Empty", "Occupied"}) do
	local state = ProximityTrigger[name];
	local begin = state.OnBeginState;
	state.OnBeginState = function(self)
		self.coopWaiting = nil;
		self.coopPending = nil;
		if (self.Properties.bActivateWithUseButton~=0 and System.IsMultiplayer()~=0) then
			System.LogAlways("[CrysisCoop] USE trigger name="..self:GetName().." state="..name.." canUse="..self:CoopCanUse());
		end
		begin(self);
		self:CoopSyncUse();
	end
end

-- A client standing in the trigger before the server enables it waits for it.
-- A player waiting inside enters once revived or once the team is in.
ProximityTrigger.Empty.OnUpdate = function(self)
	if (self.coopWaiting and self:CoopCanUse()>0) then
		System.LogAlways("[CrysisCoop] USE trigger name="..self:GetName().." waited=1");
		self.Who = self.coopWaiting;
		self:GotoState( "OccupiedUse" );
		return;
	end
	local pending = self.coopPending;
	if (pending) then
		for id in pairs(pending) do
			local entity = System.GetEntity(id);
			if (not entity) then
				pending[id] = nil;
			elseif (not self:CoopHolds(entity)) then
				pending[id] = nil;
				System.LogAlways("[CrysisCoop] FLOW trigger enters name="..self:GetName().." player="..entity:GetName());
				coopEmptyEnter(self, entity);
				if (self:GetState() ~= "Empty") then return end
			end
		end
		if (next(pending) == nil) then self.coopPending = nil end
	end
	if (not self.coopPending and not self.coopWaiting) then self:Activate(0) end
end

-- A team gate counts whoever has reached it; the team need not stand in it at once.
ProximityTrigger.Empty.OnLeaveArea = function(self, entity, areaId)
	if (self.coopPending and (self.Properties.bCoopTeam ~= 1 or self:CoopAbsent(entity))) then self.coopPending[entity.id] = nil end
	if (entity==self.coopWaiting) then
		self.coopWaiting = nil;
		if (not self.coopPending) then self:Activate(0) end
	end
end

function ProximityTrigger:OnUsed(user, idx)
	if (self:CoopRemote()) then
		if (self:GetState()=="OccupiedUse" and g_gameRules) then g_gameRules.coopUseRequest = {id=self.id, index=idx or 0}; end
		return;
	end
	local state = self[self:GetState()];
	if (state and state.OnUsed) then
		state.OnUsed(self, user, idx);
		return;
	end
	-- The server fires its trigger for the player whose press it validated.
	local mp = System.IsMultiplayer();
	if (mp and mp~=0 and user and self:CoopCanUse()>0) then
		if (g_gameRules and user.actor and user.actor:IsPlayer()) then g_gameRules.coopLastEnter = user.id; end
		self.Who = user;
		if (self.Properties.EnterDelay > 0) then
			self:SetTimer( 0,self.Properties.EnterDelay*1000 );
		else
			self:GotoState( "Occupied" );
		end
	end
end

ProximityTrigger.FlowEvents =)lua", "ProximityTrigger FlowEvents");
    // The server has no camera. Clients evaluate the source visibility, range
    // and zoom tests; the server's normal timer still owns all graph events.
    std::string& cinematic = scripts.usableScripts["Scripts/Entities/Triggers/CinematicTrigger.lua"];
    cinematic = ReadScript(gameData, "Scripts/Entities/Triggers/CinematicTrigger.lua");
    Replace(cinematic, "function CinematicTrigger:Event_Enable(sender)\n",
        "function CinematicTrigger:Event_Enable(sender)\n\tself.coopEnabled = true;\n", "CinematicTrigger Enable");
    Replace(cinematic, "function CinematicTrigger:Event_Disable(sender)\n",
        "function CinematicTrigger:Event_Disable(sender)\n\tself.coopEnabled = false;\n", "CinematicTrigger Disable");
    Replace(cinematic, "function CinematicTrigger:OnReset()\n",
        "function CinematicTrigger:OnReset()\n\tself.coopEnabled = tonumber(self.Properties.bEnabled) == 1;\n", "CinematicTrigger Reset");
    Replace(cinematic, "\tif (tonumber(self.Properties.bTriggerOnce) ~= 0) then\n\t\tself:KillTimer(self.VISIBILITY_TIMER_ID);",
        "\tif (tonumber(self.Properties.bTriggerOnce) ~= 0) then\n\t\tself.coopEnabled = false;\n\t\tself:KillTimer(self.VISIBILITY_TIMER_ID);", "CinematicTrigger Once");
    Replace(cinematic, "if (self:IsInRange() and self:IsVisible() and self:CheckZoom()) then",
        "if ((CryAction.IsServer() and System.GetCVar('g_multiplayer') ~= 0 and self.coopVisible) or "
        "((not CryAction.IsServer() or System.GetCVar('g_multiplayer') == 0) and self:IsInRange() and self:IsVisible() and self:CheckZoom())) then", "CinematicTrigger Camera");
    // MakeUsable is shared by campaign doors, props and AI entities. Their Used
    // output belongs to the server's mission graph, just like InteractiveEntity's.
    std::string& utils = scripts.usableScripts["Scripts/Utils/EntityUtils.lua"];
    utils = ReadScript(gameData, "Scripts/Utils/EntityUtils.lua");
    Replace(utils, "function MakeUsable( entity )", R"lua(-- CrysisCoop: shared campaign interaction, including derived entity classes.
local COOP_USABLE_KEY = 32030;

local function CoopRemoteUse()
    local mp = System.IsMultiplayer();
    return mp and mp~=0 and not CryAction.IsServer();
end

local function CoopCanUse(self)
    local usable = self.__usable;
    if(CoopRemoteUse())then
        usable = g_gameRules and g_gameRules.game:GetSynchedEntityValue(self.id, COOP_USABLE_KEY);
    elseif(self.bTemporaryUsable==0)then
        return 0;
    end
    if(usable==nil)then usable = self.Properties.bUsable; end
    return usable==1 and 2 or 0;
end

local function CoopSetUsable(self, usable)
    self.__usable = usable;
    local mp = System.IsMultiplayer();
    if(mp and mp~=0 and CryAction.IsServer() and g_gameRules)then
        g_gameRules.game:SetSynchedEntityValue(self.id, COOP_USABLE_KEY, usable);
    end
end

function MakeUsable( entity ))lua", "EntityUtils.lua");
    Replace(utils, "\tfunction entity:IsUsable()\n",
        "\tentity.CoopCanUse = CoopCanUse;\n"
        "\tentity.CoopSetUsable = CoopSetUsable;\n"
        "\tfunction entity:IsUsable()\n"
        "\t\tlocal mp = System.IsMultiplayer();\n"
        "\t\tif(mp and mp~=0)then return self:CoopCanUse(); end\n", "EntityUtils.lua");
    Replace(utils, "\t\tself.__usable = nil;", "\t\tself:CoopSetUsable(self.Properties.bUsable);", "EntityUtils.lua");
    // Multiplayer HUD hides an empty use message even when IsUsable succeeds.
    // Keep authored prompts; otherwise use the game's localized Use label.
    Replace(utils, "\t\treturn self.Properties.UseText;", R"lua(		local text = self.Properties.UseText;
        local mp = System.IsMultiplayer();
        if(mp and mp~=0 and EmptyString(text))then return "@pick_object"; end
        return text;)lua", "EntityUtils.lua");
    Replace(utils, "\tfunction entity:OnUsed(user, idx)\n", R"lua(	function entity:OnUsed(user, idx)
        if(CoopRemoteUse())then
            if(g_gameRules)then g_gameRules.coopUseRequest = {id=self.id, index=idx or 0}; end
            return;
        end
        local mp = System.IsMultiplayer();
        if(mp and mp~=0)then
            if(self:CoopCanUse()==0)then return; end
            if(g_gameRules and user and user.actor and user.actor:IsPlayer())then g_gameRules.coopLastEnter = user.id; end
        end
)lua", "EntityUtils.lua");
    Replace(utils, "\tfunction entity:Event_Used()", "\tentity.CoopOnUsed = entity.OnUsed;\n\tfunction entity:Event_Used()", "EntityUtils.lua");
    Replace(utils, "\t\tself.__usable = 1;", "\t\tself:CoopSetUsable(1);", "EntityUtils.lua");
    Replace(utils, "\t\tself.__usable = 0;", "\t\tself:CoopSetUsable(0);", "EntityUtils.lua");
    for (const char* name : {"BasicEntity", "PressurizedObject", "DestroyableObject"})
    {
        const std::string path = std::string("Scripts/Entities/Physics/") + name + ".lua";
        std::string& derived = scripts.usableScripts[path];
        derived = ReadScript(gameData, path.c_str());
        if (std::string(name) == "DestroyableObject")
        {
            // The headless server reports immersiveness=0. That disables the
            // original function before its gameplay explosion, physics change
            // and Explode output, even though OnHit already made the prop dead.
            Replace(derived, "function DestroyableObject:Explode()\n\tif (CryAction.IsImmersivenessEnabled() == 0) then",
                "function DestroyableObject:Explode()\n\tif (CryAction.IsImmersivenessEnabled() == 0 and not\n"
                "        (self.coopAuthoritativeDestruction or (CryAction.IsServer() and g_gameRules and g_gameRules.CoopIsPlayerSource))) then", name);
            Replace(derived, "function DestroyableObject:IsDead()", R"lua(-- Apply the server's destruction even if a native state change skipped the client callback.
function DestroyableObject:CoopApplyDestruction(destroyed, snapshot)
    self.coopAuthoritativeDestruction = true;
    self.coopDestructionSnapshot = snapshot;
    if(destroyed)then
        self:GotoState("Dead");
        if(not self.exploded)then DestroyableObject.Client.Dead.OnBeginState(self); end
    else
        self:OnReset();
        self:GotoState("Alive");
    end
    self.coopDestructionSnapshot = nil;
    self.coopAuthoritativeDestruction = nil;
end

function DestroyableObject:IsDead())lua", name);
            Replace(derived, "\t\t\tself:Explode();\n\t\t\tself.dead = true;", R"lua(            if(self.coopDestructionSnapshot)then
                -- A late join needs the final geometry and collision, without
                -- replaying the old break, sound or explosion.
                self:CoopSetUsable(0);
                self:SetCurrentSlot(1);
                self:PhysicalizeThis(1);
                self.exploded = true;
            else
                self:Explode();
            end
            self.health = 0;
            self.dead = true;)lua", name);
            Replace(derived, "\tif (pass and NumberToBool(self.Properties.bPlayerOnly) and\n\t\t  (hit.shooterId and (hit.shooterId ~= g_localActorId))) then -- damage must come from player\n\t\tpass=false;\n\tend",
                R"lua(    if (pass and NumberToBool(self.Properties.bPlayerOnly)) then
        local mp = System.IsMultiplayer();
        if(mp and mp~=0)then
            -- The authoritative server has no g_localActorId. Accept either
            -- player, including their weapons, projectiles and driven vehicles.
            pass = g_gameRules and g_gameRules.CoopIsPlayerSource and
                g_gameRules:CoopIsPlayerSource(hit.shooterId or NULL_ENTITY) or false;
        elseif(hit.shooterId and hit.shooterId ~= g_localActorId)then
            pass = false;
        end
    end)lua", name);
            Replace(derived, "\t\tBroadcastEvent(self, \"Used\")", "\t\tself:CoopOnUsed(user, idx);", name);
            Replace(derived, "function DestroyableObject:GetUsableMessage(idx)\n", R"lua(function DestroyableObject:GetUsableMessage(idx)
    local mp = System.IsMultiplayer();
    if(mp and mp~=0 and idx==2)then
        local text = self.Properties.UseText;
        return EmptyString(text) and "@pick_object" or text;
    end
)lua", name);
            Replace(derived, "\tlocal ret = nil\n\tif (self.Properties.bUsable == 1 and self.bTemporaryUsable == 1) then", R"lua(	local ret = nil;
    local usable = self.Properties.bUsable == 1 and self.bTemporaryUsable == 1;
    local mp = System.IsMultiplayer();
    if(mp and mp~=0)then usable = self:CoopCanUse()>0; end
    if(usable)then
)lua", name);
            Replace(derived, "\tlocal Properties = self.Properties;\n\tself.bTemporaryUsable=0;",
                "\tlocal Properties = self.Properties;\n\tself:CoopSetUsable(0);\n\tself.bTemporaryUsable=0;", name);
        }
        else
        {
            if (std::string(name) == "PressurizedObject")
                Replace(derived, "local playerHit = hit.shooterId == g_localActorId;",
                    "local playerHit = hit.shooterId == g_localActorId;\n"
                    "    local mp = System.IsMultiplayer();\n"
                    "    if(mp and mp~=0)then\n"
                    "        playerHit = g_gameRules and g_gameRules.CoopIsPlayerSource and\n"
                    "            g_gameRules:CoopIsPlayerSource(hit.shooterId or NULL_ENTITY) or false;\n"
                    "    end", name);
            Replace(derived, "\tif(mp and mp~=0) then\n\t\treturn 0;\n\tend",
                "\tif(mp and mp~=0) then\n\t\treturn self:CoopCanUse();\n\tend", name);
        }
    }
    // Every player and every turret is on team 0 in co-op, and a multiplayer item only takes
    // damage from another team: as in the campaign, a turret of team 0 takes any player's hits
    // (RECKONING's Warrior turrets).
    {
        const std::string path = "Scripts/Entities/Items/Item.lua";
        std::string& item = scripts.usableScripts[path];
        item = Exists(zpatch) ? [&] { ZipReader patch(zpatch); return ReadScript(patch, path.c_str()); }() : ReadScript(gameData, path.c_str());
        // Item.Server:OnHit and AlienTurret.Server:OnHit; the 1.2 patch (ZPatch1.pak) replaces the
        // whole file, so it is read from there when installed.
        const std::string from = "GetTeam(hit.shooterId)~=g_gameRules.game:GetTeam(self.id)) then";
        const std::string to = "GetTeam(hit.shooterId)~=g_gameRules.game:GetTeam(self.id) or g_gameRules.game:GetTeam(self.id)==0) then";
        int count = 0;
        for (size_t at = item.find(from); at != std::string::npos; at = item.find(from, at + to.size()), ++count)
            item.replace(at, from.size(), to);
        if (count != 2)
            throw Failure("Beklenmeyen Item.lua");
    }
    // Switch creates its visual handle locally on both peers. Without this flag
    // its runtime ID is mistaken for a shared level entity during late binding.
    scripts.switchScript = ReadScript(gameData, "Scripts/Entities/Others/Switch.lua");
    Replace(scripts.switchScript, "spawnParams.flags = 0;",
        "spawnParams.flags = ENTITY_FLAG_CLIENT_ONLY; -- Each peer owns its visual handle.", "Switch.lua");

    // The source refuses every use in multiplayer. Here the client's use goes to the
    // server, which owns whether the entity is usable and runs its graph outputs.
    std::string& script = scripts.interactiveScript;
    script = ReadScript(gameData, "Scripts/Entities/Others/InteractiveEntity.lua");
    for (size_t at; (at = script.find("\r\n")) != std::string::npos;)
        script.erase(at, 1);
    const char* what = "InteractiveEntity.lua";
    Replace(script, "function InteractiveEntity:GetUsableMessage(idx)\n", R"lua(function InteractiveEntity:GetUsableMessage(idx)
    local mp = System.IsMultiplayer();
    if(mp and mp~=0 and idx==2)then
        local text = self.Properties.UseMessage;
        return EmptyString(text) and "@pick_object" or text;
    end
)lua", what);
    Replace(script, "function InteractiveEntity:OnUsed(user, idx)\n",
        "-- CrysisCoop: matches Code/CoopRules.cpp.\n"
        "COOP_USABLE_KEY = 32030;\n"
        "\n"
        "function InteractiveEntity:CoopRemote()\n"
        "\tlocal mp = System.IsMultiplayer();\n"
        "\treturn mp and mp~=0 and not CryAction.IsServer();\n"
        "end;\n"
        "\n"
        "function InteractiveEntity:CoopCanUse()\n"
        "\treturn self.bUsable==1 and self:GetState()~=\"Destroyed\" and 2 or 0;\n"
        "end;\n"
        "\n"
        "-- A server keeps the clients' prompt in step through the synched storage.\n"
        "function InteractiveEntity:CoopSetUsable(usable)\n"
        "\tself.bUsable=usable;\n"
        "\tlocal mp = System.IsMultiplayer();\n"
        "\tif(mp and mp~=0 and CryAction.IsServer() and g_gameRules)then\n"
        "\t\tg_gameRules.game:SetSynchedEntityValue(self.id, COOP_USABLE_KEY, usable);\n"
        "\tend;\n"
        "end;\n"
        "\n"
        "function InteractiveEntity:OnUsed(user, idx)\n"
        "\tif(self:CoopRemote())then\n"
        "\t\tif(g_gameRules)then g_gameRules.coopUseRequest = {id=self.id, index=idx or 0}; end;\n"
        "\t\treturn;\n"
        "\tend;\n"
        "\tif(g_gameRules and user and user.actor and user.actor:IsPlayer())then g_gameRules.coopLastEnter = user.id; end;\n",
        what);
    Replace(script,
        "\tif(mp and mp~=0) then\n"
        "\t\treturn 0;\n"
        "\tend",
        "\tif(mp and mp~=0) then\n"
        "\t\tlocal usable = g_gameRules and g_gameRules.game:GetSynchedEntityValue(self.id, COOP_USABLE_KEY);\n"
        "\t\tif(usable==nil)then usable = self.Properties.bUsable; end;\n"
        "\t\tif((usable==1) and (self:GetState()~=\"Destroyed\"))then\n"
        "\t\t\treturn 2;\n"
        "\t\tend;\n"
        "\t\treturn 0;\n"
        "\tend",
        what);
    Replace(script,
        "\tself:ActivateOutput(\"Used\",true);",
        "\tself:ActivateOutput(\"Used\",true);\n"
        "\tlocal mp = System.IsMultiplayer();\n"
        "\tif(mp and mp~=0 and CryAction.IsServer() and g_gameRules)then\n"
        "\t\tg_gameRules.coopUsed = g_gameRules.coopUsed or {};\n"
        "\t\ttable.insert(g_gameRules.coopUsed, self.id);\n"
        "\tend;",
        what);
    Replace(script,
        "function InteractiveEntity:Event_EnableUsable()\n"
        "\tself.bUsable=1;",
        "-- The server's use, repeated where the clients can see and hear it.\n"
        "function InteractiveEntity:Event_CoopUsed()\n"
        "\tif(self.Properties.bTwoState==0)then\n"
        "\t\tself:Play();\n"
        "\t\tself:DoEffect();\n"
        "\t\tself:DoMaterialChange();\n"
        "\telseif(self:GetState()==\"TurnedOn\")then\n"
        "\t\t-- A switch (a jammer's console): its state and turn-off sound, as on the server.\n"
        "\t\tself:Stop(1);\n"
        "\t\tself:GotoState(\"TurnedOff\");\n"
        "\telseif(self:GetState()==\"TurnedOff\")then\n"
        "\t\tself:Play();\n"
        "\t\tself:GotoState(\"TurnedOn\");\n"
        "\tend;\n"
        "end;\n"
        "\n"
        "function InteractiveEntity:Event_EnableUsable()\n"
        "\tself:CoopSetUsable(1);",
        what);
    Replace(script,
        "function InteractiveEntity:Event_DisableUsable()\n"
        "\tself.bUsable=0;",
        "function InteractiveEntity:Event_DisableUsable()\n"
        "\tself:CoopSetUsable(0);",
        what);
    // The original behavior runs only on the server. Its flare is a local
    // particle spawn, so forward that one visual event to both players.
    scripts.reinforcementScript = ReadScript(gameData, "Scripts/AI/Behaviors/Personalities/Cover2/Cover2CallReinforcements.lua");
    Replace(scripts.reinforcementScript,
        "Particle.SpawnEffect(\"explosions.flare.a\", pos, dir, 1.0);",
        "local mp = System.IsMultiplayer();\n"
        "\t\tif(mp and mp~=0 and CryAction.IsServer() and g_gameRules)then\n"
        "\t\t\tg_gameRules.coopFlares = g_gameRules.coopFlares or {};\n"
        "\t\t\ttable.insert(g_gameRules.coopFlares, {pos=pos, dir=dir});\n"
        "\t\telse\n"
        "\t\t\tParticle.SpawnEffect(\"explosions.flare.a\", pos, dir, 1.0);\n"
        "\t\tend;",
        "Cover2CallReinforcements.lua");
    // A mine is built (model, physics) only in Mine.Server:OnInit. Its physics is networked,
    // so a client without it misreads the server's stream and drops the connection.
    scripts.mineScript = ReadScript(gameData, "Scripts/Entities/Others/Mine.lua");
    Replace(scripts.mineScript, "function Mine:IsUsable(user)",
        "-- CrysisCoop: a client builds the mine as Mine.Server:OnInit does; the server runs its logic.\n"
        "function Mine.Client:OnInit()\n"
        "\tif(CryAction.IsServer())then return; end;\n"
        "\tlocal props=self.Properties;\n"
        "\tlocal frog=props.FrogMine.bIsFrogMine==1 and 1 or 0;\n"
        "\tself.physics={bRigidBody=frog, bRigidBodyActive=frog, bResting=1, Density=-1, Mass=20};\n"
        "\tif(not EmptyString(props.fileModel))then self:LoadObject(0,props.fileModel); end;\n"
        "\tEntityCommon.PhysicalizeRigid(self,0,self.physics,0);\n"
        "\tself:SetCurrentSlot(0);\n"
        "\tif(props.bAdjustToTerrain==1 and props.Claymore.bIsClaymore==0)then\n"
        "\t\tlocal pos={x=0,y=0,z=0};\n"
        "\t\tCopyVector(pos,self:GetPos());\n"
        "\t\tpos.z=System.GetTerrainElevation(self:GetPos())-0.01;\n"
        "\t\tself:SetPos(pos);\n"
        "\tend;\n"
        "end;\n\n"
        "function Mine:IsUsable(user)", "Mine.lua");
    // A hazard's screen effect (Reckoning's electrified water: alien interference over the
    // whole screen) is switched by the server's AddScreenEffect and RemoveScreenEffect, sent
    // unordered: a Remove overtaking its Add, as a player wading along the area's edge sends
    // them, left the effect on for good. Single player also never meets a player dying in
    // the area and respawning elsewhere, and its fade-out never cleared the electricity.
    // A client therefore follows its own player: in the area (its own area events) and alive.
    std::string& hazard = scripts.usableScripts["Scripts/Entities/Others/Hazard.lua"];
    hazard = ReadScript(gameData, "Scripts/Entities/Others/Hazard.lua");
    Replace(hazard,
        "function Hazard.Client:AddScreenEffect(entId)\n"
        "\tlocal ent=System.GetEntity(entId);\n"
        "\tif(ent)then",
        "function Hazard.Client:AddScreenEffect(entId)\n"
        "\tlocal ent=System.GetEntity(entId);\n"
        "\t-- CrysisCoop: an Add arriving after the local player has left is stale.\n"
        "\tif(ent and not (ent==g_localActor and self.coopInside==false))then",
        "Hazard AddScreenEffect");
    Replace(hazard,
        "\t\t\telseif(dmg==\"fire\")then\n"
        "\t\t\t\tSystem.SetScreenFx(\"AlienInterference_Amount\",0);",
        "\t\t\telseif(dmg==\"electricity\")then\n"
        "\t\t\t\tSystem.SetScreenFx(\"AlienInterference_Amount\",0);",
        "Hazard DoFX");
    Replace(hazard, "Hazard.FlowEvents =", R"lua(-- CrysisCoop: on a client the screen effect follows the local player.
function Hazard:CoopClient()
	local mp = System.IsMultiplayer();
	return mp and mp~=0 and not CryAction.IsServer();
end

function Hazard:CoopLocalArea(entity, inside)
	if (not self:CoopClient() or entity==nil or entity~=g_localActor) then return end
	self.coopInside = inside;
	if (not inside) then self:CoopRemoveFX() end
end

function Hazard:CoopRemoveFX()
	local fx = self.fx and self.fx[self.dmg];
	if (fx and fx.active==1 and g_localActor) then
		System.LogAlways("[CrysisCoop] HAZARD screen effect off name="..self:GetName().." inside="..tostring(self.coopInside));
		self:RemoveScreenEffect(g_localActor);
	end
end

for _,name in ipairs({"Activated", "Deactivated"}) do
	local state = Hazard.Client[name];
	state.OnEnterArea = function(self, entity, areaId) self:CoopLocalArea(entity, true) end;
	state.OnLeaveArea = function(self, entity, areaId) self:CoopLocalArea(entity, false) end;
	local timer = state.OnTimer;
	state.OnTimer = function(self, timerId, msec)
		-- Runs while the effect is on: a player who left or died has it fade out.
		if (timerId==FX_TIMER and self:CoopClient() and g_localActor and
			(self.coopInside==false or g_localActor.actor:GetHealth()<=0)) then
			self:CoopRemoveFX();
		end
		timer(self, timerId, msec);
	end;
end

Hazard.FlowEvents =)lua", "Hazard Client");
    // An AdvancedDoor (Reckoning's punch doors and cabinets, fridge doors elsewhere) is built
    // (model, rigid body) only in AdvancedDoor.Server:OnInit. Its physics is networked, so a
    // client without it misread the server's stream and dropped; the doors were left out of
    // the levels, and with them their Breached output (Reckoning's admiral scene). A client
    // builds the door as the server does; the server runs it (use, breach, damage) and its
    // body moves on the clients through the network. Its state brings each client's portal,
    // sound and broken remains.
    std::string& door = scripts.usableScripts["Scripts/Entities/Doors/AdvancedDoor.lua"];
    door = ReadScript(gameData, "Scripts/Entities/Doors/AdvancedDoor.lua");
    // The server's player is not g_localActor: its own suit strength pushes the door.
    const std::string localUser = "if(user and user==g_localActor)then";
    const std::string anyUser = "if(user and (user==g_localActor or (CryAction.IsServer() and user.actor and user.actor:IsPlayer())) and\n"
        "\t\tuser.actorStats and user.actorStats.nanoSuitStrength)then";
    int strengths = 0;
    for (size_t at = 0; (at = door.find(localUser, at)) != std::string::npos; at += anyUser.size(), ++strengths)
        door.replace(at, localUser.size(), anyUser);
    if (strengths != 2)
        throw Failure("Beklenmeyen AdvancedDoor strength");
    Replace(door, "AdvancedDoor.FlowEvents =", R"lua(-- CrysisCoop: a door in multiplayer.
-- The game object keeps a door's updates through its own Activate (CoopEntityUpdate).
AdvancedDoor.CoopForceUpdates = true;

function AdvancedDoor:CoopRemote()
	local mp = System.IsMultiplayer();
	return mp and mp~=0 and not CryAction.IsServer();
end

-- What AdvancedDoor.Server:OnInit builds, the same rigid body on a client.
function AdvancedDoor.Client:OnInit()
	if (not self:CoopRemote()) then return end
	local props=self.Properties;
	self.locked=0;
	self.physics = {bRigidBody=1, bRigidBodyActive=1, bResting=1, Density=-1, Mass=100,
		Buoyancy={water_density=1000, water_damping=0, water_resistance=1000}};
	if(not EmptyString(props.fileModel))then
		self:LoadSubObject(0,props.fileModel,props.ModelSubObject);
	end;
	if(not EmptyString(props.fileModelDestroyed))then
		self:LoadSubObject(1, props.fileModelDestroyed,props.DestroyedSubObject);
	elseif(not EmptyString(props.DestroyedSubObject))then
		self:LoadSubObject(1,props.fileModel,props.DestroyedSubObject);
	end;
	self:SetCurrentSlot(0);
	self:PhysicalizeThis(0,0);
	self:EnablePhysics(true);
end

-- A client's use goes to the server's door, as other campaign uses do.
local coopOnUsed = AdvancedDoor.OnUsed;
function AdvancedDoor:OnUsed(user, idx)
	if (self:CoopRemote()) then
		if (g_gameRules) then g_gameRules.coopUseRequest = {id=self.id, index=idx or 0}; end
		return;
	end
	coopOnUsed(self, user, idx);
end

function AdvancedDoor:CoopCanUse()
	return self:GetState()~="Destroyed" and 2 or 0;
end

AdvancedDoor.Client.Closed =
{
	OnBeginState = function(self)
		if (not self:CoopRemote()) then return end
		if(self.Properties.bUsePortal==1)then
			System.ActivatePortal(self:GetWorldPos(),0,self.id);
		end;
		if (self.coopOpened) then self:Play(0); end
		self.coopOpened = nil;
	end,
}

AdvancedDoor.Client.Opened =
{
	OnBeginState = function(self)
		if (not self:CoopRemote()) then return end
		if(self.Properties.bUsePortal==1)then
			System.ActivatePortal(self:GetWorldPos(),1,self.id);
		end;
		self.coopOpened = true;
		self:Play(1);
	end,
}

-- The server's Explode without its explosion (the server's reaches the clients):
-- the broken door and its remains, still the same rigid body the server moves.
AdvancedDoor.Client.Destroyed =
{
	OnBeginState = function(self)
		if (not self:CoopRemote()) then return end
		local props=self.Properties;
		self:BreakToPieces(0, 0, props.Breakage.fExplodeImpulse, self.LastHit.pos, self.LastHit.impulse,
			props.Breakage.fLifeTime, props.Breakage.bSurfaceEffects);
		self:RemoveDecals();
		self:SetCurrentSlot(1);
		self:PhysicalizeThis(1,0);
	end,
}

AdvancedDoor.FlowEvents =)lua", "AdvancedDoor");
    return scripts;
}

const char* const SequenceNames[] = {"cine_0_blackAudioScreen", "cine_0_intro", "cine_1_c17intro", "cine_1_parachute_seqence",
    "cine_1_player_hitByScout"};

// What every campaign level needs on the co-op server: stand-ins for the nodes
// that need a local player, client-only copies of scene graphs and dialog timings.
class CampaignGraphs
{
protected:
    CampaignGraphs(ZipReader& gameData, ZipReader& voices) : m_gameData(gameData), m_voices(voices) {}

    // Server-side stand-ins for nodes that need a local player, see Code/CoopFlow.cpp.
    void ConvertFlowGraph(pugi::xml_node graph)
    {
        static const char* const Classes[][2] = {{"Game:LocalPlayer", "Coop:FirstPlayer"}, {"Dialog:PlayDialog", "Coop:PlayDialog"},
            {"HUD:OverlayMsg", "Coop:OverlayMsg"}, {"HUD:HUDControl", "Coop:HudControl"}, {"HUD:InterferenceEffect", "Coop:Interference"},
            {"Inventory:AddItem", "Coop:AddItem"}, {"Animations:PlaySequence", "Coop:PlaySequence"}, {"Time:TimeOfDay", "Coop:TimeOfDay"},
            {"HUD:ProgressBar", "Coop:ProgressBar"}, {"Entity:Material", "Coop:Material"}, {"Entity:MaterialParam", "Coop:MaterialParam"}, {"Sound:MusicLogicControl", "Coop:MusicLogic"},
            {"System:SaveGame", "Coop:Checkpoint"}, {"CrysisFX:ScreenFader", "Coop:ScreenFader"},
            {"Inventory:StorePlayerInventory", "Coop:StoreInventory"}, {"Mission:EndLevelNew", "Coop:EndLevel"},
            {"Game:PlayerStaging", "Coop:PlayerStaging"}, {"HUD:AirstrikeControl", "Coop:AirstrikeControl"},
            {"Inventory:HasItem", "Coop:HasItem"}, {"HUD:RadarControl", "Coop:RadarControl"}, {"Game:PlayerLink", "Coop:PlayerLink"},
            {"HUD:RadarJammer", "Coop:RadarJammer"}, {"Environment:MoonDirection", "Coop:MoonDirection"},
            {"AnimatedCharacter:ColliderMode", "Coop:ActorColliderMode"}, {"NanoSuit:FakeMaterial", "Coop:NanoMaterial"},
            {"NanoSuit:NanoSuitGet", "Coop:NanoSuitGet"}};
        pugi::xml_node nodes = Need(graph, "Nodes");
        pugi::xml_node edges = Need(graph, "Edges");
        auto byId = [&](const std::string& id) { return One(nodes, "Node[@Id='" + id + "']"); };
        // The server waits for these lines without playing them. Store local voice lengths
        // in dialogs.xml so different installed languages produce the same level.pak.
        if (!Same(Attr(graph, "MultiPlayer").c_str(), "ClientOnly"))
            for (pugi::xml_node dialog : All(nodes, "Node[@Class='Sound:Dialog']"))
            {
                if (!One(edges, "Edge[@nodeOut='" + Attr(dialog, "Id") + "']"))
                    continue;
                const std::string sound = Lower(Attr(dialog.child("Inputs"), "sound_SoundName"));
                const std::string prefix = "languages/dialog/";
                const size_t dot = sound.rfind('.');
                if (sound.compare(0, prefix.size(), prefix) != 0 || dot == std::string::npos || dot < prefix.size())
                    continue;
                m_timedVoices.insert(sound.substr(prefix.size(), dot - prefix.size()));
                Set(dialog, "Class", "Coop:Dialog");
            }
        // A cutscene starts by beaming the player to where the scene leaves them. The team goes there.
        for (pugi::xml_node edge : All(edges, "Edge[@portIn='entityId']"))
        {
            pugi::xml_node source = byId(Attr(edge, "nodeOut"));
            pugi::xml_node target = byId(Attr(edge, "nodeIn"));
            if (Same(Attr(source, "Class").c_str(), "Game:LocalPlayer") && Same(Attr(target, "Class").c_str(), "Entity:BeamEntity"))
            {
                Set(target, "Class", "Coop:BeamPlayers");
                edges.remove_child(edge);
            }
            else if (Same(Attr(source, "Class").c_str(), "Game:LocalPlayer") && Same(Attr(target, "Class").c_str(), "Game:ActorSensor"))
            {
                // Campaign events listen for actions by either player.
                Set(target, "Class", "Coop:ActorSensor");
                edges.remove_child(edge);
            }
            else if (Same(Attr(source, "Class").c_str(), "Game:LocalPlayer") &&
                (Same(Attr(target, "Class").c_str(), "Movement:MoveEntityTo") || Same(Attr(target, "Class").c_str(), "Movement:RotateEntityTo")))
            {
                // A scene ends by moving the player out of its seat (Assault's VTOL): the whole team.
                Set(target, "Class", Same(Attr(target, "Class").c_str(), "Movement:MoveEntityTo") ? "Coop:MovePlayers" : "Coop:RotatePlayers");
                edges.remove_child(edge);
            }
            else if (Same(Attr(source, "Class").c_str(), "Game:LocalPlayer") && Same(Attr(target, "Class").c_str(), "AnimatedCharacter:ColliderMode"))
            {
                // A seated scene turns off the player's collider: every player's.
                Set(target, "Class", "Coop:ColliderMode");
                edges.remove_child(edge);
            }
            else if (Same(Attr(source, "Class").c_str(), "Game:LocalPlayer") && Same(Attr(target, "Class").c_str(), "NanoSuit:ModeControl"))
            {
                // A scene breaks the player's suit (Awakening's capture): every player's.
                Set(target, "Class", "Coop:SuitMode");
                edges.remove_child(edge);
            }
            else if (Same(Attr(source, "Class").c_str(), "Game:LocalPlayer") && Same(Attr(target, "Class").c_str(), "NanoSuit:NanoSuit") &&
                !One(edges, "Edge[@nodeOut='" + Attr(target, "Id") + "']"))
            {
                // A scene picks the player's suit mode (Awakening's capture): every player's.
                // A node whose outputs report the one suit stays as it is.
                Set(target, "Class", "Coop:NanoSuit");
                edges.remove_child(edge);
            }
        }
        // A vehicle's passengers compared with the player, or the player put in (Exodus'
        // ride with Prophet starts once the player is in his LTV): the whole team.
        auto isPlayer = [&](pugi::xml_node node) {
            return Same(Attr(node, "Class").c_str(), "Game:LocalPlayer") || Same(Attr(node, "Class").c_str(), "Coop:FirstPlayer");
        };
        for (pugi::xml_node passenger : All(nodes, "Node[@Class='Vehicle:VehiclePassenger']"))
        {
            const std::string id = Attr(passenger, "Id");
            bool player = false;
            for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + id + "' and @portIn='ActorId']"))
                player = player || isPlayer(byId(Attr(edge, "nodeOut")));
            // Otherwise only where every output asks "is it the player?" (Equal's true); a
            // graph that reacts to anyone, or to anyone but the player (the Intro's VTOL), stays.
            bool asked = false, onlyPlayer = true;
            for (pugi::xml_node out : All(edges, "Edge[@nodeOut='" + id + "']"))
            {
                pugi::xml_node equal = byId(Attr(out, "nodeIn"));
                bool compared = false;
                if (Same(Attr(equal, "Class").c_str(), "Math:Equal"))
                {
                    const std::string other = Same(Attr(out, "portIn").c_str(), "A") ? "B" : "A";
                    for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + Attr(equal, "Id") + "' and @portIn='" + other + "']"))
                        compared = compared || isPlayer(byId(Attr(edge, "nodeOut")));
                    for (pugi::xml_node result : All(edges, "Edge[@nodeOut='" + Attr(equal, "Id") + "']"))
                        compared = compared && Same(Attr(result, "portOut").c_str(), "true");
                }
                asked = true;
                onlyPlayer = onlyPlayer && compared;
            }
            player = player || (asked && onlyPlayer);
            if (player && !Same(Attr(graph, "MultiPlayer").c_str(), "ClientOnly"))
                Set(passenger, "Class", "Coop:TeamPassenger");
        }
        // A vehicle seat whose passengerId is compared with the player (Exodus' PlayerInGunnerSeat
        // checks on Prophet's LTV): answer for the whole team, letting any player take the gunner seat.
        for (pugi::xml_node seat : All(nodes, "Node[@Class='Vehicle:VehicleSeat']"))
        {
            if (Same(Attr(graph, "MultiPlayer").c_str(), "ClientOnly")) continue;
            const std::string id = Attr(seat, "Id");
            bool asked = false, onlyPlayer = true;
            for (pugi::xml_node out : All(edges, "Edge[@nodeOut='" + id + "']"))
            {
                pugi::xml_node equal = byId(Attr(out, "nodeIn"));
                bool compared = false;
                if (Same(Attr(equal, "Class").c_str(), "Math:Equal"))
                {
                    const std::string other = Same(Attr(out, "portIn").c_str(), "A") ? "B" : "A";
                    for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + Attr(equal, "Id") + "' and @portIn='" + other + "']"))
                        compared = compared || isPlayer(byId(Attr(edge, "nodeOut")));
                    for (pugi::xml_node result : All(edges, "Edge[@nodeOut='" + Attr(equal, "Id") + "']"))
                        compared = compared && Same(Attr(result, "portOut").c_str(), "true");
                }
                asked = true;
                onlyPlayer = onlyPlayer && compared;
            }
            if (asked && onlyPlayer)
                Set(seat, "Class", "Coop:TeamSeat");
        }
        // Vehicle exit/seat-change lock filters (Exodus' LTV ride): relay from server to clients.
        for (pugi::xml_node filter : All(nodes, "Node[@Class='Input:ActionFilter']"))
            if (!Same(Attr(graph, "MultiPlayer").c_str(), "ClientOnly") &&
                Same(Attr(filter.child("Inputs"), "Filter").c_str(), "vehicle_no_seat_change_and_exit"))
                Set(filter, "Class", "Coop:ActionFilter");
        // A view shake, at the player's position where the graph places it there (Awakening).
        for (pugi::xml_node shake : All(nodes, "Node[@Class='Camera:CameraShake']"))
        {
            Set(shake, "Class", "Coop:CameraShake");
            for (pugi::xml_node position : All(edges, "Edge[@nodeIn='" + Attr(shake, "Id") + "' and @portIn='Position']"))
            {
                pugi::xml_node source = byId(Attr(position, "nodeOut"));
                if (!Same(Attr(source, "Class").c_str(), "Entity:EntityPos")) continue;
                for (pugi::xml_node owner : All(edges, "Edge[@nodeIn='" + Attr(source, "Id") + "' and @portIn='entityId']"))
                    if (Same(Attr(byId(Attr(owner, "nodeOut")), "Class").c_str(), "Game:LocalPlayer"))
                        Set(shake.child("Inputs") ? shake.child("Inputs") : shake.append_child("Inputs"), "AtPlayer", "1");
            }
        }
        // An entity id wired into EntityPos's pos (Harbor: US_guys, Squadmate, Hut_Guy_on_top,
        // Hut_Before) moves the entity to (id, id, id). Single player fired it once at the start;
        // the first-player node fires again whenever the first living player changes, and threw
        // both players off the map. Only the entityId link means something.
        for (pugi::xml_node position : All(nodes, "Node[@Class='Entity:EntityPos']"))
            for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + Attr(position, "Id") + "' and @portIn='pos']"))
            {
                const std::string sourceClass = Attr(byId(Attr(edge, "nodeOut")), "Class");
                if (Same(sourceClass.c_str(), "Game:LocalPlayer") || Same(sourceClass.c_str(), "Coop:FirstPlayer") ||
                    Same(sourceClass.c_str(), "Entity:EntityId"))
                    edges.remove_child(edge);
            }
        // A range check from the player (Exodus' LTV push waits until the player is 5 m away):
        // the whole team's (Coop:TeamInRange).
        for (pugi::xml_node range : All(nodes, "Node[@Class='Entity:EntitiesInRange']"))
            for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + Attr(range, "Id") + "' and @portIn='Entity1']"))
                if (In(Attr(byId(Attr(edge, "nodeOut")), "Class").c_str(), {"Game:LocalPlayer", "Coop:FirstPlayer"}))
                {
                    Set(range, "Class", "Coop:TeamInRange");
                    edges.remove_child(edge);
                }
        // The player as Entity2 (Village, Assault, Reckoning, Onslaught): the other entity
        // becomes the target the team is measured from.
        for (pugi::xml_node range : All(nodes, "Node[@Class='Entity:EntitiesInRange']"))
            for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + Attr(range, "Id") + "' and @portIn='Entity2']"))
                if (In(Attr(byId(Attr(edge, "nodeOut")), "Class").c_str(), {"Game:LocalPlayer", "Coop:FirstPlayer"}))
                {
                    Set(range, "Class", "Coop:TeamInRange");
                    edges.remove_child(edge);
                    for (pugi::xml_node other : All(edges, "Edge[@nodeIn='" + Attr(range, "Id") + "' and @portIn='Entity1']"))
                        Set(other, "portIn", "Entity2");
                    if (pugi::xml_node inputs = range.child("Inputs"))
                        if (pugi::xml_attribute fixed = inputs.attribute("Entity1"))
                            Set(inputs, "Entity2", fixed.value());
                }
        // The player's first-person weapon animation (Core's weapon floating as the
        // gravity goes): each client plays it on its own selected item.
        for (pugi::xml_node animation : All(nodes, "Node[@Class='Crysis:ItemAnimation']"))
        {
            Set(animation, "Class", "Coop:ItemAnimation");
            for (pugi::xml_node item : All(edges, "Edge[@nodeIn='" + Attr(animation, "Id") + "' and @portIn='ItemId']"))
                edges.remove_child(item);
        }
        // Rescue's VTOL arrival uses the older Finished name for the same
        // completion event exposed by our sequence node as Done.
        for (pugi::xml_node edge : All(edges, "Edge[@portOut='Finished']"))
            if (Same(Attr(byId(Attr(edge, "nodeOut")), "Class").c_str(), "Animations:PlaySequence"))
                Set(edge, "portOut", "Done");
        // Some pickup graphs compare ActorSensor's item ID and then award ammo
        // to the local player. Carry the matched item ID to the co-op node so
        // it can give the award to that pickup's player on the server.
        for (pugi::xml_node ammo : All(nodes, "Node[@Class='Inventory:AddAmmo']"))
        {
            const std::string id = Attr(ammo, "Id");
            std::string sensor, matchedItem;
            for (pugi::xml_node add : All(edges, "Edge[@nodeIn='" + id + "' and @portIn='Add']"))
            {
                pugi::xml_node equal = byId(Attr(add, "nodeOut"));
                if (!Same(Attr(equal, "Class").c_str(), "Math:Equal") || !Same(Attr(add, "portOut").c_str(), "true")) continue;
                for (pugi::xml_node input : All(edges, "Edge[@nodeIn='" + Attr(equal, "Id") + "' and @portOut='ItemPickedUp']"))
                {
                    pugi::xml_node source = byId(Attr(input, "nodeOut"));
                    if (Same(Attr(source, "Class").c_str(), "Coop:ActorSensor")) sensor = Attr(source, "Id");
                }
                for (pugi::xml_node input : All(edges, "Edge[@nodeIn='" + Attr(equal, "Id") + "' and @portOut='Id']"))
                {
                    pugi::xml_node source = byId(Attr(input, "nodeOut"));
                    if (Same(Attr(source, "Class").c_str(), "Entity:EntityId")) matchedItem = Attr(source, "Id");
                }
            }
            if (sensor.empty() || matchedItem.empty()) continue;
            Set(ammo, "Class", "Coop:AddPickupAmmo");
            AddElement(edges, "Edge", {{"nodeIn", id}, {"nodeOut", matchedItem}, {"portIn", "Item"},
                {"portOut", "Id"}, {"enabled", "1"}});
        }
        // A placed item whose pickup completes an objective (Reckoning's TAC gun) is the
        // team's, as the objective is: the pickup gives every player one.
        int teamItemId = 0;
        for (pugi::xml_node node : Elements(nodes))
            teamItemId = std::max(teamItemId, std::atoi(Attr(node, "Id").c_str()));
        for (pugi::xml_node equal : All(nodes, "Node[@Class='Math:Equal']"))
        {
            const std::string id = Attr(equal, "Id");
            std::string matchedItem;
            bool picked = false;
            for (pugi::xml_node input : All(edges, "Edge[@nodeIn='" + id + "']"))
            {
                pugi::xml_node source = byId(Attr(input, "nodeOut"));
                picked = picked || (Same(Attr(source, "Class").c_str(), "Coop:ActorSensor") && Attr(input, "portOut") == "ItemPickedUp");
                if (Same(Attr(source, "Class").c_str(), "Entity:EntityId") && Attr(input, "portOut") == "Id") matchedItem = Attr(source, "Id");
            }
            if (!picked || matchedItem.empty()) continue;
            std::vector<std::pair<std::string, std::string>> open{{id, "true"}};
            std::unordered_set<std::string> seen{id};
            bool objective = false;
            while (!open.empty() && !objective)
            {
                const auto [current, port] = open.back();
                open.pop_back();
                for (pugi::xml_node edge : All(edges, "Edge[@nodeOut='" + current + "' and not(@enabled='0')]"))
                {
                    if (!port.empty() && Attr(edge, "portOut") != port) continue;
                    pugi::xml_node target = byId(Attr(edge, "nodeIn"));
                    if (Same(Attr(target, "Class").c_str(), "entity:MissionObjective") && Same(Attr(edge, "portIn").c_str(), "Completed"))
                        objective = true;
                    else if (In(Attr(target, "Class").c_str(), {"Logic:Any", "Logic:Once", "Logic:All", "Logic:Blocker", "Time:Delay"}) &&
                        seen.insert(Attr(target, "Id")).second)
                        open.push_back({Attr(target, "Id"), ""});
                }
            }
            if (!objective) continue;
            const std::string share = std::to_string(++teamItemId);
            AddElement(nodes, "Node", {{"Id", share}, {"Class", "Coop:TeamItem"}, {"pos", "0,0,0"}});
            AddElement(edges, "Edge", {{"nodeIn", share}, {"nodeOut", id}, {"portIn", "Trigger"}, {"portOut", "true"}, {"enabled", "1"}});
            AddElement(edges, "Edge", {{"nodeIn", share}, {"nodeOut", matchedItem}, {"portIn", "Item"}, {"portOut", "Id"}, {"enabled", "1"}});
        }
        for (pugi::xml_node node : Elements(nodes))
        {
            const std::string nodeClass = Attr(node, "Class");
            for (const auto& replacement : Classes)
                if (Same(nodeClass.c_str(), replacement[0]))
                    Set(node, "Class", replacement[1]);
            // A one-shot AIAnim ends with its clip, which only the clients play.
            // A looped one (signal 2) holds a state the server's graph does leave.
            if (Same(nodeClass.c_str(), "AI:AIAnim") && Attr(node.child("Inputs"), "signal") != "2")
                Set(node, "Class", "Coop:AIAnim");
            // The source's bAutoDisable and AI:AutoDisable stay: the server applies
            // the auto-disable against every player (CCoopAIActivation).
            if (Same(nodeClass.c_str(), "Animations:PlaySequence") &&
                    Same(Attr(node.child("Inputs"), "seq_Sequence_File").c_str(), "Planes"))
            {
                // The opening already owns Planes' tracks; Water_Splash must not
                // start/stop it a second time.
                const std::string id = Attr(node, "Id");
                nodes.remove_child(node);
                RemoveEdges(edges, "Edge", id);
            }
        }
        // A jammer's console has done its work once the jammer is off. The source
        // leaves Recovery's switched-off console usable (a second use only turns
        // it back on, with no effect), so the prompt stayed after the use.
        for (pugi::xml_node jammer : All(nodes, "Node[@Class='Coop:RadarJammer']"))
        {
            const std::string jammerId = Attr(jammer, "Id");
            std::vector<std::string> open{jammerId};
            std::unordered_set<std::string> seen{jammerId}, consoles;
            for (size_t at = 0; at < open.size() && at < 32; ++at)
                for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + open[at] + "']"))
                {
                    if (open[at] == jammerId && !Same(Attr(edge, "portIn").c_str(), "Deactivate"))
                        continue;
                    pugi::xml_node source = byId(Attr(edge, "nodeOut"));
                    const std::string sourceClass = Attr(source, "Class");
                    if (Same(sourceClass.c_str(), "entity:InteractiveEntity") &&
                        In(Attr(edge, "portOut").c_str(), {"Used", "TurnedOff", "TurnedOn"}))
                        consoles.insert(Attr(source, "Id"));
                    else if (sourceClass.rfind("Logic:", 0) == 0 && seen.insert(Attr(source, "Id")).second)
                        open.push_back(Attr(source, "Id"));
                }
            for (const std::string& console : consoles)
                AddElement(edges, "Edge", {{"nodeIn", console}, {"nodeOut", jammerId}, {"portIn", "DisableUsable"},
                    {"portOut", "Deactivated"}, {"enabled", "1"}});
        }
        // A graph that moves a placed entity (Assault's gates) moves it on the server only:
        // the rules send its transform to the clients while it moves.
        {
            int trackId = 0;
            for (pugi::xml_node node : Elements(nodes))
                trackId = std::max(trackId, std::atoi(Attr(node, "Id").c_str()));
            std::unordered_set<std::string> tracked;
            // A hinged door is turned (RotateEntityTo) or set in place (BeamEntity, EntityPos)
            // the same way: Reckoning's carrier doors. Only scenery is followed; actors and
            // vehicles the graphs place have their own network position.
            auto scenery = [&](pugi::xml_node node)
            {
                const std::string path = "/*/Objects/Entity[@EntityGuid='" + Attr(node, "EntityGUID_64") + "']";
                return In(Attr(graph.root().select_node(path.c_str()).node(), "EntityClass").c_str(), {"BasicEntity", "AnimObject"});
            };
            auto placed = [&](pugi::xml_node node)
            {
                const std::string nodeClass = Attr(node, "Class");
                if (Same(nodeClass.c_str(), "Movement:MoveEntityTo"))
                    return true;
                if (Same(nodeClass.c_str(), "Movement:RotateEntityTo") || Same(nodeClass.c_str(), "Entity:BeamEntity"))
                    return scenery(node);
                if (!Same(nodeClass.c_str(), "Entity:EntityPos"))
                    return false;
                // The same node reads a transform; it sets one only through these ports.
                for (pugi::xml_node edge : Elements(edges))
                    if (Attr(edge, "nodeIn") == Attr(node, "Id") && In(Attr(edge, "portIn").c_str(), {"pos", "rotate"}))
                        return scenery(node);
                return false;
            };
            for (pugi::xml_node node : All(nodes, "Node[@EntityGUID_64]"))
            {
                if (!placed(node) || !tracked.insert(Attr(node, "EntityGUID_64")).second)
                    continue;
                pugi::xml_node track = nodes.append_child("Node");
                for (const char* attribute : {"EntityGUID", "EntityGUID_64"})
                    if (node.attribute(attribute))
                        Set(track, attribute, Attr(node, attribute));
                Set(track, "Id", std::to_string(++trackId));
                Set(track, "Class", "Coop:TrackTransform");
            }
            // Actor snapshots carry motion, but a scripted beam is a teleport: reset
            // the client's animation origin too, even for an idle with no root correction.
            for (pugi::xml_node node : All(nodes, "Node[@Class='Entity:BeamEntity'][@EntityGUID_64]"))
            {
                if (scenery(node)) continue;
                pugi::xml_node relay = nodes.append_child("Node");
                for (const char* attribute : {"EntityGUID", "EntityGUID_64"})
                    if (node.attribute(attribute)) Set(relay, attribute, Attr(node, attribute));
                const std::string id = std::to_string(++trackId);
                Set(relay, "Id", id);
                Set(relay, "Class", "Coop:ActorBeam");
                AddElement(edges, "Edge", {{"nodeOut", Attr(node, "Id")}, {"portOut", "Done"},
                    {"nodeIn", id}, {"portIn", "Trigger"}, {"enabled", "1"}});
            }
            // Each client makes a tracked turn itself, as the original node does, rather than
            // following the server's samples: a relay node gets the same inputs.
            std::vector<std::pair<std::string, std::string>> relays; // RotateEntityTo id -> relay id
            for (pugi::xml_node node : All(nodes, "Node[@Class='Movement:RotateEntityTo'][@EntityGUID_64]"))
            {
                if (!placed(node))
                    continue;
                pugi::xml_node relay = nodes.append_child("Node");
                for (const char* attribute : {"EntityGUID", "EntityGUID_64"})
                    if (node.attribute(attribute))
                        Set(relay, attribute, Attr(node, attribute));
                Set(relay, "Id", std::to_string(++trackId));
                Set(relay, "Class", "Coop:RotateRelay");
                if (pugi::xml_node inputs = node.child("Inputs"))
                    relay.append_copy(inputs);
                relays.emplace_back(Attr(node, "Id"), Attr(relay, "Id"));
            }
            std::vector<pugi::xml_node> relayed;
            for (pugi::xml_node edge : Elements(edges))
                for (const auto& relay : relays)
                    if (Attr(edge, "nodeIn") == relay.first &&
                        In(Attr(edge, "portIn").c_str(), {"Destination", "DynamicUpdate", "Time", "Start", "Stop", "entityId"}))
                        relayed.push_back(edge);
            for (pugi::xml_node edge : relayed)
                for (const auto& relay : relays)
                    if (Attr(edge, "nodeIn") == relay.first)
                        Set(edges.append_copy(edge), "nodeIn", relay.second);
        }
        // Purely visual entities live on the clients: each event sent to one goes there too.
        int nextId = 0;
        for (pugi::xml_node node : Elements(nodes))
            nextId = std::max(nextId, std::atoi(Attr(node, "Id").c_str()));
        ++nextId;
        std::unordered_map<std::string, int> forwards;
        for (pugi::xml_node edge : Elements(edges))
        {
            pugi::xml_node target = byId(Attr(edge, "nodeIn"));
            if (!target)
                continue;
            const std::string port = Attr(edge, "portIn");
            if (!In(Attr(target, "Class").c_str(), ClientEntities) && !In(Attr(target, "Class").c_str(), PhysicsAreas) &&
                !(Same(Attr(target, "Class").c_str(), "entity:AnimObject") && In(port.c_str(), ClientAnimationEvents)) &&
                !(In(Attr(target, "Class").c_str(), ClientDoorEntities) && In(port.c_str(), ClientDoorEvents)))
                continue;
            // Objective HUD calls are replicated with persistent state, rather
            // than replaying the entity's Lua state independently on each client.
            if (Same(Attr(target, "Class").c_str(), "entity:MissionObjective"))
                continue;
            // A use goes through the server's own use, which the clients then repeat.
            if (Same(port.c_str(), "Use") && Same(Attr(target, "Class").c_str(), "entity:InteractiveEntity"))
                continue;
            const std::string key = Lower(Attr(target, "Id") + "." + port);
            if (!forwards.count(key))
            {
                pugi::xml_node forward = nodes.append_child("Node");
                for (const char* attribute : {"EntityGUID", "EntityGUID_64", "GraphEntity"})
                    if (target.attribute(attribute))
                        Set(forward, attribute, Attr(target, attribute));
                Set(forward, "Id", std::to_string(nextId));
                Set(forward, "Class", "Coop:EntityEvent");
                Set(forward.append_child("Inputs"), "Event", port);
                forwards[key] = nextId++;
            }
            pugi::xml_node copy = edges.append_copy(edge);
            Set(copy, "nodeIn", std::to_string(forwards[key]));
            Set(copy, "portIn", "Trigger");
        }
    }

    // Moves a scene graph's visual part to a client-only trigger placed before the entity.
    void SplitSceneGraph(pugi::xml_node entity, pugi::xml_node objects)
    {
        static const std::initializer_list<const char*> SceneVisuals = {"Animations:AttachmentControl", "Entity:MaterialClone",
            "Entity:MaterialParam", "Entity:CharAttachmentMaterialParam", "NanoSuit:FakeMaterial", "Camera:ViewShake",
            // A scene's prop poses once it is over (Assault's and Rescue's VTOL door).
            "Animations:PlayAnimation",
            // A scene seen through the player's binoculars (Assault's meet-Bradley scene).
            "HUD:Binoculars",
            // Reckoning's screens in its scenes (the CDC, the bridge).
            "Entity:FlashInvoke"};
        pugi::xml_node graph = entity.child("FlowGraph");
        if (!One(graph, "Nodes/Node[@Class='Animations:PlaySequence']"))
            return;
        pugi::xml_document scratch;
        pugi::xml_node clientGraph = scratch.append_copy(graph);
        Set(clientGraph, "MultiPlayer", "ClientOnly");
        pugi::xml_node nodes = Need(clientGraph, "Nodes");
        pugi::xml_node edges = Need(clientGraph, "Edges");
        auto byId = [&](const std::string& id) { return One(nodes, "Node[@Id='" + id + "']"); };
        auto sequence = [](pugi::xml_node node) { return Same(Attr(node, "Class").c_str(), "Animations:PlaySequence"); };
        // A scene's prop weapon lives on the clients alone; so does its firing (Ascension's opening).
        auto visual = [&](pugi::xml_node node)
        {
            return In(Attr(node, "Class").c_str(), SceneVisuals) || ScreenEffect(Attr(node, "Class").c_str()) ||
                (Same(Attr(node, "Class").c_str(), "Weapon:FireWeapon") && m_sceneWeapons.count(Attr(node, "EntityGUID_64"))) ||
                // A scene's prop held on a character's bone (Island's grabbed Hawker on the Scout's claw).
                (Same(Attr(node, "Class").c_str(), "Game:ScriptCommand") && AttachObjectCommand(Attr(node.child("Inputs"), "Command")));
        };
        auto kept = [&](pugi::xml_node node)
        {
            const std::string nodeClass = Attr(node, "Class");
            return sequence(node) || visual(node) || In(nodeClass.c_str(), SceneLogic) ||
                // The fire's target.
                Same(nodeClass.c_str(), "Entity:EntityId") ||
                (Same(nodeClass.c_str(), "entity:AreaTrigger") && m_sceneTriggers.count(Attr(node, "EntityGUID_64"))) ||
                Same(nodeClass.c_str(), "entity:ParticleEffect");
        };
        // The scene's start and end reach the client copy through Coop:SceneEvents in
        // place of the sequence. Without them a scene's last depth of field stays on.
        // What started the sequence, or a token set as it ended, stands for that moment.
        for (pugi::xml_node edge : Elements(edges))
        {
            pugi::xml_node source = byId(Attr(edge, "nodeOut"));
            pugi::xml_node target = byId(Attr(edge, "nodeIn"));
            if (!source || !target || !kept(target) || kept(source))
                continue;
            std::string node, port;
            if (Same(Attr(source, "Class").c_str(), "Mission:SetGameToken"))
            {
                for (pugi::xml_node cause : All(edges, "Edge[@nodeIn='" + Attr(source, "Id") + "' and @portIn='Trigger']"))
                    if (sequence(byId(Attr(cause, "nodeOut"))))
                        node = Attr(cause, "nodeOut"), port = Attr(cause, "portOut");
            }
            else
            {
                for (pugi::xml_node start : All(edges, "Edge[@nodeOut='" + Attr(target, "Id") + "' and @portIn='Trigger']"))
                    if (sequence(byId(Attr(start, "nodeIn"))))
                        node = Attr(start, "nodeIn"), port = "Started";
            }
            if (!node.empty())
            {
                Set(edge, "nodeOut", node);
                Set(edge, "portOut", port);
            }
        }
        // What only the server's logic knows and that leads to a visual (Core's exit
        // door opens once enough aliens are dead) reaches the copy through Coop:ClientRelay.
        bool hasVisual = false;
        for (pugi::xml_node node : Elements(nodes))
            hasVisual = hasVisual || visual(node);
        if (!hasVisual)
            return;
        std::unordered_set<std::string> feeds;
        std::vector<std::string> open;
        for (pugi::xml_node node : Elements(nodes))
            if (visual(node))
                feeds.insert(Attr(node, "Id")), open.push_back(Attr(node, "Id"));
        while (!open.empty())
        {
            const std::string id = open.back();
            open.pop_back();
            for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + id + "']"))
            {
                pugi::xml_node source = byId(Attr(edge, "nodeOut"));
                if (source && In(Attr(source, "Class").c_str(), SceneLogic) && feeds.insert(Attr(source, "Id")).second)
                    open.push_back(Attr(source, "Id"));
            }
        }
        int nextId = 0;
        for (pugi::xml_node node : Elements(nodes))
            nextId = std::max(nextId, std::atoi(Attr(node, "Id").c_str()));
        std::unordered_map<std::string, std::string> relays;
        for (pugi::xml_node edge : Elements(edges))
        {
            pugi::xml_node source = byId(Attr(edge, "nodeOut"));
            if (!source || kept(source) || !feeds.count(Attr(edge, "nodeIn")) || Same(Attr(edge, "enabled").c_str(), "0"))
                continue;
            const std::string key = Attr(edge, "nodeOut") + "." + Attr(edge, "portOut");
            if (!relays.count(key))
            {
                const std::string relay = "r" + std::to_string(m_nextRelayId++);
                const std::string serverNode = std::to_string(++nextId), clientNode = std::to_string(++nextId);
                pugi::xml_node send = Need(graph, "Nodes").append_child("Node");
                Set(send, "Id", serverNode);
                Set(send, "Class", "Coop:ClientRelay");
                Set(send.append_child("Inputs"), "Relay", relay);
                AddElement(Need(graph, "Edges"), "Edge", {{"nodeIn", serverNode}, {"nodeOut", Attr(edge, "nodeOut")},
                    {"portIn", "In"}, {"portOut", Attr(edge, "portOut")}, {"enabled", "1"}});
                pugi::xml_node receive = nodes.append_child("Node");
                Set(receive, "Id", clientNode);
                Set(receive, "Class", "Coop:ClientRelay");
                Set(receive.append_child("Inputs"), "Relay", relay);
                relays[key] = clientNode;
            }
            Set(edge, "nodeOut", relays[key]);
            Set(edge, "portOut", "Out");
        }
        for (pugi::xml_node edge : Elements(edges))
            if (sequence(byId(Attr(edge, "nodeIn"))))
                edges.remove_child(edge);
            else if (sequence(byId(Attr(edge, "nodeOut"))) && Same(Attr(edge, "portOut").c_str(), "Finished"))
                Set(edge, "portOut", "Done");
        for (pugi::xml_node node : Elements(nodes))
            if (sequence(node))
            {
                const std::string file = Attr(node.child("Inputs"), "seq_Sequence_File");
                Set(node, "Class", "Coop:SceneEvents");
                node.remove_child("Inputs");
                Set(node.append_child("Inputs"), "seq_Sequence_File", file);
            }
        for (pugi::xml_node node : Elements(nodes))
        {
            const std::string nodeClass = Attr(node, "Class");
            const bool trigger = Same(nodeClass.c_str(), "entity:AreaTrigger") && m_sceneTriggers.count(Attr(node, "EntityGUID_64"));
            if (trigger || Same(nodeClass.c_str(), "Coop:SceneEvents") || Same(nodeClass.c_str(), "Coop:ClientRelay") || visual(node) ||
                In(nodeClass.c_str(), SceneLogic) || Same(nodeClass.c_str(), "Entity:EntityId"))
                continue;
            // A client's own particle effect reports the events it gets (Awakening's
            // ship glow and interference ramps); the server forwards what it is sent.
            if (Same(nodeClass.c_str(), "entity:ParticleEffect"))
            {
                for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + Attr(node, "Id") + "']"))
                    edges.remove_child(edge);
                continue;
            }
            const std::string id = Attr(node, "Id");
            nodes.remove_child(node);
            RemoveEdges(edges, "Edge", id);
        }
        // An attachment answers its Hide/Show at once with Hidden/Shown, and the source's
        // server logic may wait on that answer (Reckoning's crew hide their goggles and
        // helmet, then walk to their posts and loop their idles). The attachment leaves
        // the server, so its logic is fed straight from what hid or showed it.
        {
            pugi::xml_node serverNodes = Need(graph, "Nodes");
            pugi::xml_node serverEdges = Need(graph, "Edges");
            auto serverById = [&](const std::string& id) { return One(serverNodes, "Node[@Id='" + id + "']"); };
            auto attachment = [](pugi::xml_node node) { return Same(Attr(node, "Class").c_str(), "Animations:AttachmentControl"); };
            auto answeredBy = [](const std::string& output) -> const char*
            {
                if (Same(output.c_str(), "Hidden")) return "Hide";
                if (Same(output.c_str(), "Shown")) return "Show";
                return nullptr;
            };
            // The server-side ports that reach an attachment's input, through chained attachments.
            std::function<void(const std::string&, const char*, std::vector<std::pair<std::string, std::string>>&, int)> causes =
                [&](const std::string& id, const char* input, std::vector<std::pair<std::string, std::string>>& found, int depth)
            {
                if (depth > 8) return;
                for (pugi::xml_node edge : All(serverEdges, "Edge[@nodeIn='" + id + "']"))
                {
                    if (!Same(Attr(edge, "portIn").c_str(), input) || Same(Attr(edge, "enabled").c_str(), "0"))
                        continue;
                    pugi::xml_node source = serverById(Attr(edge, "nodeOut"));
                    if (!source) continue;
                    if (attachment(source))
                    {
                        if (const char* previous = answeredBy(Attr(edge, "portOut")))
                            causes(Attr(source, "Id"), previous, found, depth + 1);
                    }
                    else if (!visual(source))
                        found.emplace_back(Attr(source, "Id"), Attr(edge, "portOut"));
                }
            };
            std::vector<std::array<std::string, 4>> bridges;
            for (pugi::xml_node edge : Elements(serverEdges))
            {
                pugi::xml_node source = serverById(Attr(edge, "nodeOut"));
                pugi::xml_node target = serverById(Attr(edge, "nodeIn"));
                const char* input = source && attachment(source) ? answeredBy(Attr(edge, "portOut")) : nullptr;
                if (!input || !target || visual(target) || Same(Attr(edge, "enabled").c_str(), "0"))
                    continue;
                std::vector<std::pair<std::string, std::string>> found;
                causes(Attr(source, "Id"), input, found, 0);
                for (const auto& cause : found)
                    bridges.push_back({cause.first, cause.second, Attr(target, "Id"), Attr(edge, "portIn")});
            }
            for (const auto& bridge : bridges)
                if (!One(serverEdges, "Edge[@nodeOut='" + bridge[0] + "' and @portOut='" + bridge[1] + "' and @nodeIn='" +
                        bridge[2] + "' and @portIn='" + bridge[3] + "']"))
                    AddElement(serverEdges, "Edge", {{"nodeIn", bridge[2]}, {"nodeOut", bridge[0]}, {"portIn", bridge[3]},
                        {"portOut", bridge[1]}, {"enabled", "1"}});
        }
        for (pugi::xml_node node : Elements(Need(graph, "Nodes")))
        {
            if (!visual(node))
                continue;
            const std::string id = Attr(node, "Id");
            node.parent().remove_child(node);
            RemoveEdges(graph, "Edges/Edge", id);
        }
        // A trigger without an area of its own only carries the graph.
        pugi::xml_node holder = objects.insert_child_before("Entity", entity);
        Set(holder, "Name", Attr(entity, "Name") + "_Client");
        Set(holder, "Pos", Attr(entity, "Pos"));
        Set(holder, "EntityClass", "AreaTrigger");
        Set(holder, "EntityId", std::to_string(m_nextClientGraphId++));
        Set(holder.append_child("Properties"), "bEnabled", "0");
        // A client spawns its scene weapon after this graph has resolved its entities.
        for (pugi::xml_node node : All(nodes, "Node[@Class='Weapon:FireWeapon']"))
        {
            const std::string weapon = Attr(node, "EntityGUID_64");
            Set(node, "Class", "Coop:SceneFire");
            node.remove_attribute("EntityGUID");
            node.remove_attribute("EntityGUID_64");
            Set(Need(node, "Inputs"), "Weapon", weapon);
            node.child("Inputs").remove_attribute("entityId");
        }
        // The headless server draws no character; each client binds the scene's prop itself.
        for (pugi::xml_node node : All(nodes, "Node[@Class='Game:ScriptCommand']"))
        {
            std::array<std::string, 3> names;
            if (!AttachObjectCommand(Attr(node.child("Inputs"), "Command"), &names))
                continue;
            Set(node, "Class", "Coop:AttachObject");
            node.remove_child("Inputs");
            pugi::xml_node inputs = node.append_child("Inputs");
            Set(inputs, "t_Activate", "0");
            Set(inputs, "Character", names[0]);
            Set(inputs, "Object", names[1]);
            Set(inputs, "Attachment", names[2]);
        }
        holder.append_copy(clientGraph);
    }

    // Outside a movie, frost depends on this player's own movement. Keep the
    // original logic on each client and synchronize only the mission tokens it
    // reads. The server still owns the world effects in the rest of the graph.
    void SplitLocalEffects(pugi::xml_node entity, pugi::xml_node objects)
    {
        pugi::xml_node graph = entity.child("FlowGraph");
        const auto effects = All(graph, "Nodes/Node[@Class='Image:EffectFrost']");
        if (effects.empty()) return;
        std::unordered_set<std::string> kept;
        for (pugi::xml_node node : effects) kept.insert(Attr(node, "Id"));
        bool changed = true;
        while (changed)
        {
            changed = false;
            for (pugi::xml_node edge : All(graph, "Edges/Edge"))
                if (kept.count(Attr(edge, "nodeIn")))
                {
                    pugi::xml_node source = One(graph, "Nodes/Node[@Id='" + Attr(edge, "nodeOut") + "']");
                    if (Same(Attr(source, "Class").c_str(), "Mission:SetGameToken")) continue;
                    changed = kept.insert(Attr(edge, "nodeOut")).second || changed;
                }
        }
        pugi::xml_node holder = objects.insert_child_before("Entity", entity);
        Set(holder, "Name", Attr(entity, "Name") + "_LocalEffects");
        Set(holder, "Pos", Attr(entity, "Pos"));
        Set(holder, "EntityClass", "AreaTrigger");
        Set(holder, "EntityId", std::to_string(m_nextClientGraphId++));
        Set(holder.append_child("Properties"), "bEnabled", "0");
        pugi::xml_node copy = holder.append_copy(graph);
        Set(copy, "MultiPlayer", "ClientOnly");
        for (pugi::xml_node node : All(copy, "Nodes/Node"))
        {
            if (!kept.count(Attr(node, "Id"))) node.parent().remove_child(node);
            else if (In(Attr(node, "Class").c_str(), {"Mission:GameToken", "Mission:CheckGameToken"}))
                m_clientTokens.insert(Attr(node.child("Inputs"), "gametoken_Token"));
        }
        for (pugi::xml_node edge : All(copy, "Edges/Edge"))
            if (!kept.count(Attr(edge, "nodeIn")) || !kept.count(Attr(edge, "nodeOut"))) edge.parent().remove_child(edge);
        for (pugi::xml_node node : effects)
        {
            RemoveEdges(graph, "Edges/Edge", Attr(node, "Id"));
            node.parent().remove_child(node);
        }
    }

    // A scene's track events also start what the clients alone play, such as its
    // music: a graph plays a pattern as a dummy trigger is "entered" at a set time.
    // Forwarded at the server's time, it would come as early as a client's movie
    // falls behind. Each client's own movie runs these chains in a client-only copy.
    void SplitSceneTimedGraph(pugi::xml_node entity, pugi::xml_node objects)
    {
        pugi::xml_node graph = entity.child("FlowGraph");
        pugi::xml_node nodes = graph.child("Nodes");
        pugi::xml_node edges = graph.child("Edges");
        auto byId = [&](const std::string& id) { return One(nodes, "Node[@Id='" + id + "']"); };
        // The scene's triggers, then the logic that only they drive.
        std::unordered_set<std::string> timed;
        for (pugi::xml_node node : Elements(nodes))
            if (Same(Attr(node, "Class").c_str(), "entity:AreaTrigger") && m_sceneTriggers.count(Attr(node, "EntityGUID_64")))
                timed.insert(Attr(node, "Id"));
        for (bool grown = !timed.empty(); grown;)
        {
            grown = false;
            for (pugi::xml_node node : Elements(nodes))
            {
                const std::string id = Attr(node, "Id");
                if (timed.count(id) || !In(Attr(node, "Class").c_str(), SceneLogic))
                    continue;
                bool fed = false, onlyTimed = true;
                for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + id + "']"))
                {
                    fed = true;
                    onlyTimed = onlyTimed && timed.count(Attr(edge, "nodeOut"));
                }
                if (fed && onlyTimed)
                    grown = timed.insert(id).second;
            }
        }
        std::unordered_set<std::string> kept = timed;
        std::vector<pugi::xml_node> moved;
        for (pugi::xml_node edge : Elements(edges))
        {
            pugi::xml_node target = byId(Attr(edge, "nodeIn"));
            if (!timed.count(Attr(edge, "nodeOut")) || !target || !In(Attr(target, "Class").c_str(), ClientEntities))
                continue;
            moved.push_back(edge);
            kept.insert(Attr(target, "Id"));
        }
        if (moved.empty())
            return;
        pugi::xml_document scratch;
        pugi::xml_node clientGraph = scratch.append_copy(graph);
        Set(clientGraph, "MultiPlayer", "ClientOnly");
        pugi::xml_node clientNodes = Need(clientGraph, "Nodes");
        pugi::xml_node clientEdges = Need(clientGraph, "Edges");
        for (pugi::xml_node node : Elements(clientNodes))
            if (!kept.count(Attr(node, "Id")))
                clientNodes.remove_child(node);
        for (pugi::xml_node edge : Elements(clientEdges))
            if (!timed.count(Attr(edge, "nodeOut")) || !kept.count(Attr(edge, "nodeIn")))
                clientEdges.remove_child(edge);
        // The server no longer forwards these; the rest of its graph stays.
        for (pugi::xml_node edge : moved)
            edges.remove_child(edge);
        pugi::xml_node holder = objects.insert_child_before("Entity", entity);
        Set(holder, "Name", Attr(entity, "Name") + "_ClientScene");
        Set(holder, "Pos", Attr(entity, "Pos"));
        Set(holder, "EntityClass", "AreaTrigger");
        Set(holder, "EntityId", std::to_string(m_nextClientGraphId++));
        Set(holder.append_child("Properties"), "bEnabled", "0");
        holder.append_copy(clientGraph);
    }

    // What a graph plays for the player alone: a sound on them or in their ears, a
    // view shake, a screen filter (Onslaught's and Awakening's earthquakes). The
    // headless server has no listener, view or screen, and the clients run no level
    // graph, so nobody saw or heard them. Each client runs them in a client-only copy
    // with the flow logic that feeds them; what only the server's graph knows (a
    // trigger entered, a token, a scene's end) reaches it through Coop:ClientRelay.
    void SplitClientPresentation(pugi::xml_node entity, pugi::xml_node objects)
    {
        static const std::initializer_list<const char*> Presentation = {"Sound:PlaySoundEvent", "Sound:Dialog", "Sound:SoundMood",
            "Camera:ViewShake", "entity:Lightning"};
        static const std::initializer_list<const char*> ClientLogic = {"Math:SetNumber", "Game:LocalPlayer", "Time:Time"};
        pugi::xml_node graph = entity.child("FlowGraph");
        pugi::xml_node nodes = graph.child("Nodes");
        pugi::xml_node edges = graph.child("Edges");
        if (!nodes || Same(Attr(graph, "MultiPlayer").c_str(), "ClientOnly"))
            return;
        auto byId = [&](const std::string& id) { return One(nodes, "Node[@Id='" + id + "']"); };
        // Areas whose Enter and Leave switch the viewer's weather on and off (Reckoning's
        // deck rain and lightning): each client runs them for its own player.
        std::unordered_set<std::string> viewerAreas;
        // Arithmetic on a placed entity's or the player's position: each client works it
        // out for its own player, as single player does. On the server it followed the
        // first player and streamed every result each frame (Onslaught's waterfall spray).
        // Only a chain the client can compute whole moves; one fed by the server's
        // logic stays there and relays its result, or the relay would carry each input.
        std::unordered_map<std::string, bool> measuredIds;
        std::function<bool(pugi::xml_node)> measured = [&](pugi::xml_node node)
        {
            const std::string id = Attr(node, "Id");
            const auto known = measuredIds.find(id);
            if (known != measuredIds.end())
                return known->second;
            measuredIds[id] = false;
            const std::string nodeClass = Attr(node, "Class");
            const bool math = !nodeClass.compare(0, 5, "Math:") || !nodeClass.compare(0, 5, "Vec3:");
            if (!math && !Same(nodeClass.c_str(), "Entity:EntityPos"))
                return false;
            bool fed = math, player = false;
            for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + id + "']"))
            {
                pugi::xml_node source = byId(Attr(edge, "nodeOut"));
                const std::string sourceClass = Attr(source, "Class");
                if (Same(sourceClass.c_str(), "Game:LocalPlayer"))
                    player = player || Same(Attr(edge, "portIn").c_str(), "entityId");
                else if (!math || !source || !measured(source))
                    return false;
            }
            const bool result = fed || player || !Attr(node, "EntityGUID_64").empty();
            measuredIds[id] = result;
            return result;
        };
        auto local = [&](pugi::xml_node node)
        {
            const std::string nodeClass = Attr(node, "Class");
            return In(nodeClass.c_str(), SceneLogic) || In(nodeClass.c_str(), ClientLogic) || measured(node) ||
                (Same(nodeClass.c_str(), "entity:AreaTrigger") && m_sceneTriggers.count(Attr(node, "EntityGUID_64"))) ||
                viewerAreas.count(Attr(node, "Id"));
        };
        // A node moves when the server's graph needs nothing back from it and the
        // entity it plays on is one the client has: its own player or a placed one.
        std::unordered_set<std::string> moved;
        for (pugi::xml_node node : Elements(nodes))
        {
            if (!In(Attr(node, "Class").c_str(), Presentation) && !ScreenEffect(Attr(node, "Class").c_str()))
                continue;
            bool movable = !One(edges, "Edge[@nodeOut='" + Attr(node, "Id") + "']");
            for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + Attr(node, "Id") + "']"))
                if (Same(Attr(edge, "portIn").c_str(), "entityId") &&
                    !Same(Attr(byId(Attr(edge, "nodeOut")), "Class").c_str(), "Game:LocalPlayer"))
                    movable = false;
            if (movable)
                moved.insert(Attr(node, "Id"));
        }
        if (moved.empty())
            return;
        // A screen filter or the sky's lightning is what the viewer stands in. When an
        // area both turns it on as it is entered and off as it is left, the server's
        // trigger (occupied while any player is inside) would rain on the screen of a
        // player indoors; each client's copy of the area counts its own player instead.
        // The tokens on the way are set on the client too; the server keeps its own.
        auto weather = [&](pugi::xml_node node)
        {
            const std::string nodeClass = Attr(node, "Class");
            // Also a sound the area starts and stops (Reckoning's Geiger counter is a Sound:Dialog);
            // both Enter and Leave must reach it, so a spoken line stays the team's.
            return moved.count(Attr(node, "Id")) && (ScreenEffect(nodeClass.c_str()) || Same(nodeClass.c_str(), "entity:Lightning") ||
                In(nodeClass.c_str(), {"Sound:PlaySoundEvent", "Sound:Dialog"}));
        };
        for (pugi::xml_node area : Elements(nodes))
        {
            // The graph's own trigger (Exodus' SphereFX) names no entity: it is the graph's.
            const std::string areaGuid = area.attribute("GraphEntity") ? Attr(entity, "EntityGuid") : Attr(area, "EntityGUID_64");
            if (!Same(Attr(area, "Class").c_str(), "entity:AreaTrigger") || m_sceneTriggers.count(areaGuid))
                continue;
            pugi::xml_node placed = One(objects, "Entity[@EntityGuid='" + areaGuid + "']");
            if (!placed || !Same(Attr(placed, "EntityClass").c_str(), "AreaTrigger"))
                continue;
            // A scene's light cue (Core's AB8_cine_lightsequence_HUD) is the whole team's.
            if (Lower(Attr(placed, "Name")).find("cine") != std::string::npos)
                continue;
            std::unordered_set<std::string> chain;
            bool both = true;
            for (const char* port : {"Enter", "Leave"})
            {
                bool reaches = false;
                std::unordered_set<std::string> seen;
                std::vector<std::string> open;
                for (pugi::xml_node edge : All(edges, "Edge[@nodeOut='" + Attr(area, "Id") + "' and @portOut='" + port + "']"))
                    open.push_back(Attr(edge, "nodeIn"));
                while (!open.empty())
                {
                    const std::string id = open.back();
                    open.pop_back();
                    pugi::xml_node node = byId(id);
                    if (!node || !seen.insert(id).second)
                        continue;
                    if (weather(node))
                    {
                        reaches = true;
                        continue;
                    }
                    const std::string nodeClass = Attr(node, "Class");
                    if (!In(nodeClass.c_str(), SceneLogic) && !In(nodeClass.c_str(), ClientLogic) &&
                        !Same(nodeClass.c_str(), "Mission:SetGameToken"))
                        continue;
                    chain.insert(id);
                    for (pugi::xml_node edge : All(edges, "Edge[@nodeOut='" + id + "']"))
                        open.push_back(Attr(edge, "nodeIn"));
                }
                both = both && reaches;
            }
            if (!both)
                continue;
            viewerAreas.insert(Attr(area, "Id"));
            for (const std::string& id : chain)
                if (Same(Attr(byId(id), "Class").c_str(), "Mission:SetGameToken"))
                    viewerAreas.insert(id);
            Set(Need(placed, "Properties"), "bCoopViewer", "1");
        }
        // The flow logic that feeds them runs on the client too; the server keeps its own.
        std::unordered_set<std::string> kept = moved;
        std::vector<std::string> open(moved.begin(), moved.end());
        while (!open.empty())
        {
            const std::string id = open.back();
            open.pop_back();
            for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + id + "']"))
            {
                pugi::xml_node source = byId(Attr(edge, "nodeOut"));
                if (source && local(source) && kept.insert(Attr(source, "Id")).second)
                    open.push_back(Attr(source, "Id"));
            }
        }
        pugi::xml_document scratch;
        pugi::xml_node clientGraph = scratch.append_copy(graph);
        Set(clientGraph, "MultiPlayer", "ClientOnly");
        pugi::xml_node clientNodes = Need(clientGraph, "Nodes");
        pugi::xml_node clientEdges = Need(clientGraph, "Edges");
        for (pugi::xml_node node : Elements(clientNodes))
            if (!kept.count(Attr(node, "Id")))
                clientNodes.remove_child(node);
            else if (Same(Attr(node, "Class").c_str(), "Game:LocalPlayer"))
                Set(node, "Class", "Coop:LocalPlayer");
            else if (node.attribute("GraphEntity") && viewerAreas.count(Attr(node, "Id")))
            {
                // In its copy, the graph's own trigger is named: the copy belongs to another entity.
                node.remove_attribute("GraphEntity");
                Set(node, "EntityGUID_64", Attr(entity, "EntityGuid"));
            }
        int nextId = 0;
        for (pugi::xml_node node : Elements(nodes))
            nextId = std::max(nextId, std::atoi(Attr(node, "Id").c_str()));
        std::unordered_map<std::string, std::pair<std::string, std::string>> relays;
        for (pugi::xml_node edge : Elements(clientEdges))
        {
            if (!kept.count(Attr(edge, "nodeIn")))
            {
                clientEdges.remove_child(edge);
                continue;
            }
            if (kept.count(Attr(edge, "nodeOut")))
                continue;
            // One relay per server output: the server's node sends, the client's fires.
            const std::string key = Attr(edge, "nodeOut") + "." + Attr(edge, "portOut");
            if (!relays.count(key))
            {
                const std::string relay = "r" + std::to_string(m_nextRelayId++);
                const std::string serverNode = std::to_string(++nextId), clientNode = std::to_string(++nextId);
                pugi::xml_node send = nodes.append_child("Node");
                Set(send, "Id", serverNode);
                Set(send, "Class", "Coop:ClientRelay");
                Set(send.append_child("Inputs"), "Relay", relay);
                AddElement(edges, "Edge", {{"nodeIn", serverNode}, {"nodeOut", Attr(edge, "nodeOut")}, {"portIn", "In"},
                    {"portOut", Attr(edge, "portOut")}, {"enabled", "1"}});
                pugi::xml_node receive = clientNodes.append_child("Node");
                Set(receive, "Id", clientNode);
                Set(receive, "Class", "Coop:ClientRelay");
                Set(receive.append_child("Inputs"), "Relay", relay);
                relays[key] = {relay, clientNode};
            }
            Set(edge, "nodeOut", relays[key].second);
            Set(edge, "portOut", "Out");
        }
        for (const std::string& id : moved)
        {
            nodes.remove_child(byId(id));
            RemoveEdges(edges, "Edge", id);
        }
        // The source lists edges by their output node; keep that order.
        std::vector<pugi::xml_node> sorted = Elements(clientEdges);
        std::stable_sort(sorted.begin(), sorted.end(), [](pugi::xml_node a, pugi::xml_node b)
            { return std::atoi(Attr(a, "nodeOut").c_str()) < std::atoi(Attr(b, "nodeOut").c_str()); });
        for (pugi::xml_node edge : sorted)
            clientEdges.append_move(edge);
        pugi::xml_node holder = objects.insert_child_before("Entity", entity);
        Set(holder, "Name", Attr(entity, "Name") + "_ClientFX");
        Set(holder, "Pos", Attr(entity, "Pos"));
        Set(holder, "EntityClass", "AreaTrigger");
        Set(holder, "EntityId", std::to_string(m_nextClientGraphId++));
        Set(holder.append_child("Properties"), "bEnabled", "0");
        holder.append_copy(clientGraph);
    }

    // The server cannot time a voice it never plays, so the scripts go along with
    // each line's length, from its audio header and size in the installed language pack.
    std::string BuildDialogs(const std::string& level)
    {
        const auto& voices = VoiceIndex();
        pugi::xml_document dialogs;
        pugi::xml_node root = dialogs.append_child("Dialogs");
        const std::string prefix = "libs/dialogs/" + level + "/";
        for (mz_uint index = 0; index < m_gameData.Count(); ++index)
        {
            const std::string entryName = m_gameData.Name(index);
            const std::string lower = Lower(entryName);
            if (lower.size() <= prefix.size() + 4 || lower.compare(0, prefix.size(), prefix) != 0 ||
                lower.compare(lower.size() - 4, 4, ".dlg") != 0)
                continue;
            pugi::xml_document script;
            Load(script, m_gameData.Read(index), entryName);
            pugi::xml_node dialog = root.append_child("Dialog");
            Set(dialog, "Name", Attr(script.document_element(), "Name"));
            // A line without a voice keeps its place and delay, as the dialog
            // system plays it: a client whose language has the voice still says it.
            for (pugi::xml_node source : All(script.document_element(), "Line"))
            {
                const std::string sound = Attr(source, "sound");
                const auto voice = sound.empty() ? voices.end() : voices.find(CoopLanguage::NormalizeZipPath("languages/dialog/" + sound + ".mp2"));
                pugi::xml_node line = dialog.append_child("Line");
                Set(line, "Sound", sound);
                Set(line, "Actor", Attr(source, "actor"));
                Set(line, "Delay", Attr(source, "delay"));
                const double duration = voice == voices.end() ? -1.0 : VoiceLength(voice->second, sound);
                Set(line, "Duration", duration > 0 ? Format(duration) : "0");
            }
        }
        for (const std::string& sound : m_timedVoices)
        {
            const double duration = VoiceLength(sound);
            if (duration > 0)
                AddElement(root, "Voice", {{"Sound", sound}, {"Duration", Format(duration)}});
        }
        return Save(dialogs);
    }

    // A voice's length in seconds, from its MPEG audio (or WAV) header and size.
    // Returns -1 if empty, unreadable or unrecognized so a non-standard localization entry never aborts generation.
    double VoiceLength(mz_uint index, const std::string& sound)
    {
        try
        {
            const mz_uint64 totalSize = m_voices.Size(index);
            if (totalSize < 4)
                return -1;

            size_t offset = 0;
            std::string head = m_voices.Head(index, size_t(std::min<mz_uint64>(totalSize, 64)));
            if (head.size() < 4)
                return -1;

            // Optional ID3v2 tag before the MPEG frames.
            if (head.size() >= 10 && head[0] == 'I' && head[1] == 'D' && head[2] == '3')
            {
                const size_t tagSize =
                    ((static_cast<unsigned char>(head[6]) & 0x7f) << 21) |
                    ((static_cast<unsigned char>(head[7]) & 0x7f) << 14) |
                    ((static_cast<unsigned char>(head[8]) & 0x7f) << 7) |
                    (static_cast<unsigned char>(head[9]) & 0x7f);
                offset = 10 + tagSize;
                if (offset + 4 > totalSize || offset > 65536)
                    return -1;
                head = m_voices.Head(index, size_t(std::min<mz_uint64>(totalSize, offset + 64)));
                if (head.size() < offset + 4)
                    return -1;
            }

            const unsigned char* bytes = reinterpret_cast<const unsigned char*>(head.data() + offset);
            const size_t avail = head.size() - offset;

            // RIFF/WAVE fallback (some fan localizations store PCM WAV under a .mp2 name).
            if (avail >= 44 && std::memcmp(bytes, "RIFF", 4) == 0 && std::memcmp(bytes + 8, "WAVE", 4) == 0)
            {
                const std::string wavHead = m_voices.Head(index, size_t(std::min<mz_uint64>(totalSize, 4096)));
                const unsigned char* w = reinterpret_cast<const unsigned char*>(wavHead.data());
                uint32_t byteRate = 0;
                uint32_t dataSize = 0;
                size_t pos = 12;
                while (pos + 8 <= wavHead.size())
                {
                    const uint32_t chunkSize = uint32_t(w[pos + 4]) | (uint32_t(w[pos + 5]) << 8) |
                        (uint32_t(w[pos + 6]) << 16) | (uint32_t(w[pos + 7]) << 24);
                    if (std::memcmp(w + pos, "fmt ", 4) == 0 && pos + 20 <= wavHead.size())
                        byteRate = uint32_t(w[pos + 16]) | (uint32_t(w[pos + 17]) << 8) |
                            (uint32_t(w[pos + 18]) << 16) | (uint32_t(w[pos + 19]) << 24);
                    else if (std::memcmp(w + pos, "data", 4) == 0)
                    {
                        dataSize = chunkSize;
                        break;
                    }
                    if (chunkSize > wavHead.size() - pos - 8)
                        break;
                    pos += 8 + size_t(chunkSize) + (chunkSize & 1);
                }
                if (byteRate > 0 && dataSize > 0)
                    return double(dataSize) / double(byteRate);
                return -1;
            }

            // MPEG-1 / MPEG-2 / MPEG-2.5 Layer I / II / III frame header.
            if (bytes[0] != 0xff || (bytes[1] & 0xe0) != 0xe0)
            {
                Print("Uyarı: tanınmayan ses biçimi atlandı: %s", sound.c_str());
                return -1;
            }
            const int version = (bytes[1] >> 3) & 3;
            const int layer = (bytes[1] >> 1) & 3;
            const int bitrateIdx = bytes[2] >> 4;
            if (version == 1 || layer == 0 || bitrateIdx == 0 || bitrateIdx >= 15)
            {
                Print("Uyarı: tanınmayan ses biçimi atlandı: %s", sound.c_str());
                return -1;
            }
            static const int Mpeg1Layer1[15] = {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448};
            static const int Mpeg1Layer2[15] = {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384};
            static const int Mpeg1Layer3[15] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
            static const int Mpeg2Layer1[15] = {0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256};
            static const int Mpeg2Layer23[15] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
            const int* bitrates = version == 3
                ? (layer == 3 ? Mpeg1Layer1 : layer == 2 ? Mpeg1Layer2 : Mpeg1Layer3)
                : (layer == 3 ? Mpeg2Layer1 : Mpeg2Layer23);
            return double(totalSize - offset) * 8 / (bitrates[bitrateIdx] * 1000);
        }
        catch (const Failure&)
        {
            Print("Uyarı: ses kaydı okunamadı, atlandı: %s", sound.c_str());
            return -1;
        }
    }

    const std::unordered_map<std::string, mz_uint>& VoiceIndex()
    {
        if (!m_voiceIndexBuilt)
        {
            const mz_uint count = m_voices.Count();
            m_voiceIndex.reserve(count);
            for (mz_uint index = 0; index < count; ++index)
                m_voiceIndex[CoopLanguage::NormalizeZipPath(m_voices.Name(index))] = index;
            m_voiceIndexBuilt = true;
        }
        return m_voiceIndex;
    }

    // `sound` as a dialog script names it (harbor/major_strickland_...); -1 if no such voice.
    double VoiceLength(const std::string& sound)
    {
        const auto& voices = VoiceIndex();
        const auto it = voices.find(CoopLanguage::NormalizeZipPath("languages/dialog/" + sound + ".mp2"));
        return it == voices.end() ? -1 : VoiceLength(it->second, sound);
    }

    ZipReader& m_gameData;
    ZipReader& m_voices;
    std::unordered_map<std::string, mz_uint> m_voiceIndex;
    bool m_voiceIndexBuilt = false;
    std::set<std::string> m_timedVoices;
    // The scenes' dummy triggers, which their track events "enter".
    std::unordered_set<std::string> m_sceneTriggers;
    // Placed weapons a scene holds on a character's bone, by GUID: client-only props.
    std::unordered_set<std::string> m_sceneWeapons;
    int m_nextClientGraphId = 5400;
    int m_nextRelayId = 1;
    std::unordered_set<std::string> m_clientTokens;
protected:
    // Game:DamageActor on the local player, as a trigger is entered (Reckoning's
    // water and jet blast): the player who entered it.
    static void DamageEnteringPlayers(pugi::xml_node graph, pugi::xml_node graphOwner, const std::unordered_map<std::string, std::string>& names, bool allowFail = true)
    {
        pugi::xml_node nodes = graph.child("Nodes");
        pugi::xml_node edges = graph.child("Edges");
        auto byId = [&](const std::string& id) { return One(nodes, "Node[@Id='" + id + "']"); };
        for (pugi::xml_node damage : All(nodes, "Node[@Class='Game:DamageActor']"))
        {
            const std::string id = Attr(damage, "Id");
            pugi::xml_node owner = One(edges, "Edge[@nodeIn='" + id + "' and @portIn='entityId']");
            if (!owner || !In(Attr(byId(Attr(owner, "nodeOut")), "Class").c_str(), {"Game:LocalPlayer", "Coop:FirstPlayer"}))
                continue;
            std::vector<std::string> open = {id}, areas, areaNodes;
            bool presented = false;
            std::unordered_set<std::string> seen = {id};
            while (!open.empty())
            {
                const std::string current = open.back();
                open.pop_back();
                for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + current + "']"))
                {
                    if (current == id && !Same(Attr(edge, "portIn").c_str(), "Trigger"))
                        continue;
                    pugi::xml_node source = byId(Attr(edge, "nodeOut"));
                    const std::string sourceClass = Attr(source, "Class");
                    if (In(sourceClass.c_str(), {"entity:AreaTrigger", "entity:ProximityTrigger"}) && Same(Attr(edge, "portOut").c_str(), "Enter"))
                    {
                        // A trigger graph's own entity (Exodus' Kill_trigger) has no GUID on the node.
                        const auto name = names.find(Lower(source.attribute("GraphEntity") ? Attr(graphOwner, "EntityGuid") : Attr(source, "EntityGUID_64")));
                        if (name != names.end()) areas.push_back(name->second);
                        areaNodes.push_back(Attr(source, "Id"));
                    }
                    else if (In(sourceClass.c_str(), {"Logic:Any", "Time:Delay", "Logic:Blocker", "Logic:Once"}) && seen.insert(Attr(source, "Id")).second)
                        open.push_back(Attr(source, "Id"));
                    // Exodus' cliff: Enter fades out, the fade plays a sound, the sound's Done kills.
                    // The headless server plays no sound; the chain is replaced by Enter below.
                    else if (In(sourceClass.c_str(), {"Sound:PlaySoundEvent", "CrysisFX:ScreenFader", "Coop:ScreenFader"}) && seen.insert(Attr(source, "Id")).second)
                    {
                        open.push_back(Attr(source, "Id"));
                        presented = true;
                    }
                }
            }
            if (areas.empty())
            {
                // Outside any trigger, a lethal hit on the player is a fail state: the team
                // fails together. The same moment's HUD break or fade stays off every screen.
                const int amount = std::atoi(Attr(damage.child("Inputs"), "damage").c_str());
                if (!allowFail || amount < 500)
                    continue;
                Set(damage, "Class", "Coop:TeamFail");
                edges.remove_child(owner);
                for (pugi::xml_node cause : All(edges, "Edge[@nodeIn='" + id + "' and @portIn='Trigger']"))
                    for (pugi::xml_node edge : All(edges, "Edge[@nodeOut='" + Attr(cause, "nodeOut") + "' and @portOut='" + Attr(cause, "portOut") + "']"))
                    {
                        const std::string targetClass = Attr(byId(Attr(edge, "nodeIn")), "Class");
                        if (In(targetClass.c_str(), {"CrysisFX:ScreenFader", "Coop:ScreenFader"}) ||
                            (In(targetClass.c_str(), {"HUD:HUDControl", "Coop:HudControl"}) && Same(Attr(edge, "portIn").c_str(), "BreakSeq")))
                            edges.remove_child(edge);
                    }
                continue;
            }
            std::string list;
            for (const std::string& area : areas)
                list += (list.empty() ? "" : ",") + area;
            Set(damage, "Class", "Coop:DamageEntered");
            Set(damage.child("Inputs") ? damage.child("Inputs") : damage.append_child("Inputs"), "Areas", list);
            edges.remove_child(owner);
            if (presented)
            {
                for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + id + "' and @portIn='Trigger']"))
                    edges.remove_child(edge);
                for (const std::string& area : areaNodes)
                    AddElement(edges, "Edge", {{"nodeIn", id}, {"nodeOut", area}, {"portIn", "Trigger"}, {"portOut", "Enter"}, {"enabled", "1"}});
            }
            // The same entry fading the screen out or breaking the HUD (Exodus' cliff
            // Kill_trigger) did it for every player, for good: single player reloaded a save.
            for (const std::string& area : areaNodes)
                for (pugi::xml_node edge : All(edges, "Edge[@nodeOut='" + area + "' and @portOut='Enter']"))
                {
                    pugi::xml_node target = byId(Attr(edge, "nodeIn"));
                    const std::string targetClass = Attr(target, "Class");
                    if (In(targetClass.c_str(), {"CrysisFX:ScreenFader", "Coop:ScreenFader"}) ||
                        (In(targetClass.c_str(), {"HUD:HUDControl", "Coop:HudControl"}) && Same(Attr(edge, "portIn").c_str(), "BreakSeq")))
                        edges.remove_child(edge);
                }
        }
    }

};

class IntroBuilder : public CampaignGraphs
{
public:
    IntroBuilder(ZipReader& island, ZipReader& gameData, ZipReader& voices, Level& base)
        : CampaignGraphs(gameData, voices), m_island(island), m_base(base)
    {
    }

    size_t Build(const std::wstring& staging)
    {
        Load(m_original, m_island.Read("mission_mission0.xml"), "mission_mission0.xml");
        Load(m_movie, m_island.Read("moviedata.xml"), "moviedata.xml");
        Load(m_originalLevelData, m_island.Read("leveldata.xml"), "leveldata.xml");
        m_originalRoot = m_original.document_element();
        for (pugi::xml_node entity : All(m_originalRoot, "Objects/Entity"))
        {
            m_byGuid[Lower(Attr(entity, "EntityGuid"))] = entity;
            m_byId[Lower(Attr(entity, "EntityId"))] = entity;
        }
        BuildSequences();
        SelectEntities();
        // A scene's graph also dresses its own actors and the camera, from the scene's track
        // events. The server has no renderer, so that part moves to a copy that only clients run.
        for (pugi::xml_node node : All(m_movie, "//Sequence/Nodes/Node[@EntityGUID and Track/@ParamId='4']"))
            m_sceneTriggers.insert(Attr(node, "EntityGUID"));
        BuildMission();
        // The opening comes from intro.xml; the campaign's later scenes stay here.
        for (pugi::xml_node sequence : All(m_movie, "MovieData/Mission/SequenceData/Sequence"))
        {
            const std::string name = Attr(sequence, "Name");
            bool opening = In(name.c_str(), {"cine_1_c17_extro", "cine_1_Scout_flyBy", "Planes"});
            for (const char* sequenceName : SequenceNames)
                opening = opening || Same(name.c_str(), sequenceName);
            if (opening)
                sequence.parent().remove_child(sequence);
        }
        Set(m_base.levelInfo.document_element(), "Name", "CoopIntro");
        pugi::xml_node levelData = m_base.levelData.document_element();
        Set(Need(levelData, "LevelInfo"), "Name", "CoopIntro");
        // The base level drops these. The source graphs keep their state in tokens, and the music entities name act1's themes.
        for (const char* library : {"MusicLibrary", "GameTokensLibraryReferences"})
            levelData.append_copy(Need(m_originalLevelData.document_element(), library));

        std::map<std::string, std::string> replaced = LevelXml(m_base);
        replaced["moviedata.xml"] = Save(m_movie);
        WriteLevelPak(m_island, staging + L"\\level.pak", replaced);
        WriteFile(staging + L"\\intro.xml", Save(m_intro));
        WriteFile(staging + L"\\flight.xml", Save(m_flight));
        WriteFile(staging + L"\\dialogs.xml", BuildDialogs("island"));
        return m_selected.size();
    }

private:
    // A local graph event moved onto a sequence's clock; the movie binding selects the entity.
    void AddEvent(pugi::xml_node sequence, const std::string& name, const char* time, const char* action)
    {
        pugi::xml_node node = One(sequence, "Nodes/Node[@Name='" + name + "']");
        if (!node)
        {
            pugi::xml_node entity = One(m_originalRoot, "Objects/Entity[@Name='" + name + "']");
            if (!entity)
                throw Failure("Kaynak efekt yok: " + name);
            node = AddElement(Need(sequence, "Nodes"), "Node", {{"Id", Attr(entity, "EntityId")}, {"Type", "1"}, {"Name", name},
                {"Pos", Attr(entity, "Pos")}, {"Rotate", "1,0,0,0"}, {"Scale", "1,1,1"}, {"EntityGUID", Attr(entity, "EntityGuid")}});
            AddElement(node, "Track", {{"ParamId", "4"}, {"Flags", "0"}, {"StartTime", "0"}, {"EndTime", "50"}});
        }
        AddElement(Need(node, "Track[@ParamId='4']"), "Key", {{"time", time}, {"event", action}});
    }

    pugi::xml_node MovieSequence(const char* name)
    {
        pugi::xml_node sequence = One(m_movie, std::string("MovieData/Mission/SequenceData/Sequence[@Name='") + name + "']");
        if (!sequence)
            throw Failure(std::string("Kaynak ara sahne yok: ") + name);
        return sequence;
    }

    void BuildSequences()
    {
        pugi::xml_node intro = m_intro.append_child("SequenceData");
        // FG Water_Splash lights these with the jump and puts them out in the water.
        std::vector<std::string> distantLights;
        for (int index = 1; index <= 8; ++index)
            distantLights.push_back("citylights" + std::to_string(index));
        for (int index = 1; index <= 6; ++index)
            distantLights.push_back("Plane" + std::to_string(index));
        for (const char* name : SequenceNames)
        {
            pugi::xml_node sequence = intro.append_copy(MovieSequence(name));
            // The server owns scheduling; local playback must not pause MP physics.
            Set(sequence, "Flags", "296");
            if (Same(name, "cine_0_intro"))
            {
                // SP's first six seconds use a FlowGraph fade. Keep the camera bound
                // from zero when that local-player graph is absent in co-op.
                pugi::xml_node cameraTrack = Need(sequence, "Nodes/Node[@Type='2']/Track[@ParamId='6']");
                Set(cameraTrack.prepend_copy(Need(cameraTrack, "Key")), "time", "0");
            }
            if (Same(name, "cine_1_parachute_seqence"))
                BuildParachute(sequence, distantLights);
            if (Same(name, "cine_1_player_hitByScout"))
            {
                // The source plays this scene without bars, through the broken HUD.
                Set(sequence, "Flags", "40");
                // The rest of Island.Scout_Touch, one line after another as the dialog plays them.
                pugi::xml_node lines = Need(sequence, "Nodes/Node[@Name='cine_1_PlayerHitByScoutSounds']/Track[@ParamId='7']");
                pugi::xml_node line = Need(intro,
                    "Sequence[@Name='cine_1_parachute_seqence']/Nodes/Node[@Type='2']/Track[@ParamId='7']/Key[@time='33.799995']");
                const char* const entries[][3] = {{"0.465", "psycho_island_ab1_00027", "0.914"}, {"1.379", "jester_island_ab1_00028", "0.862"},
                    {"2.241", "nomad_island_ab1_00029", "4.023"}, {"6.264", "prophet_island_ab1_00030", "3.448"}};
                for (const auto& entry : entries)
                {
                    pugi::xml_node key = lines.append_copy(line);
                    Set(key, "time", entry[0]);
                    Set(key, "filename", std::string("languages/dialog/island/") + entry[1] + ".mp2");
                    Set(key, "duration", entry[2]);
                }
                // The source beams the player through the Water_Splash area here.
                for (const std::string& light : distantLights)
                    AddEvent(sequence, light, "13.95", "Disable");
                // FG_cine_1 hides the squad's jump models once this scene is done.
                for (const char* jumper : {"cine_1_aztec_jumping_aniObj", "cine_1_jester_jumping_aniObj",
                        "cine_1_sykes_jumping_aniObj", "cine_1_barnes_jumping_aniObj"})
                    AddEvent(sequence, jumper, "14", "Hide");
            }
            for (pugi::xml_node node : All(sequence, "Nodes/Node[@EntityGUID]"))
            {
                const auto entity = m_byGuid.find(Lower(Attr(node, "EntityGUID")));
                if (entity == m_byGuid.end())
                    throw Failure("Ara sahnedeki varlık bulunamadı: " + Attr(node, "EntityGUID"));
                Select(Attr(entity->second, "EntityId"));
            }
        }
    }

    void BuildParachute(pugi::xml_node sequence, const std::vector<std::string>& distantLights)
    {
        Set(sequence, "Flags", "32");
        pugi::xml_node nodes = Need(sequence, "Nodes");
        // The source C17 departure runs alongside the player descent.
        for (pugi::xml_node node : All(MovieSequence("cine_1_c17_extro"), "Nodes/Node[@EntityGUID]"))
            nodes.append_copy(node);
        // The plane lights fly the source's Planes sequence from the same moment.
        for (pugi::xml_node node : All(MovieSequence("Planes"), "Nodes/Node[@EntityGUID]"))
            nodes.append_copy(node);
        for (const std::string& light : distantLights)
            AddEvent(sequence, light, "0", "Enable");
        // SwitchClouds_Off_trigger: the falling player reaches its area 3.6 s out.
        for (const char* effect : {"cine_1_fake_cloud_pfx", "cine_1_dust_in_C17_pfx"})
            AddEvent(sequence, effect, "3.6", "Disable");
        // The source graph starts the Scout 0.1 s after the sequence's 28.475 s
        // trigger and, one second after its hit, cuts to the next sequence.
        Set(sequence, "EndTime", "39.1");
        for (pugi::xml_node source : All(MovieSequence("cine_1_Scout_flyBy"), "Nodes/Node[@EntityGUID]"))
        {
            pugi::xml_node scout = nodes.append_copy(source);
            const bool isScout = Same(Attr(source, "Name").c_str(), "cine_1_Scout");
            for (pugi::xml_node key : All(scout, "Track/Key"))
            {
                Set(key, "time", Format(Parse(Attr(key, "time")) + 28.575));
                if (isScout)
                    Set(key, "event", Same(Attr(key, "event").c_str(), "Enable") ? "UnHide" : "Hide");
            }
            if (isScout)
            {
                // The source Scout's AnimationGraph flew it; this copy starts the same loop.
                pugi::xml_node start = Need(scout, "Track[@ParamId='4']/Key[1]");
                pugi::xml_node animate = start.parent().insert_copy_after(start, start);
                Set(animate, "time", "28.6");
                Set(animate, "event", "StartAnimation");
            }
            for (pugi::xml_node track : All(scout, "Track[@EndTime]"))
                Set(track, "EndTime", "50");
        }
        // These graph sounds join the Scene's sound tracks on the shared clock.
        pugi::xml_node pull = Need(sequence, "Nodes/Node[@Type='2']/Track[@ParamId='8']/Key[@time='37.900002']");
        pugi::xml_node warning = pull.parent().insert_copy_before(pull, pull);
        Set(warning, "time", "34.975");
        Set(warning, "filename", "Sounds/environment:island_sfx:alien_attack_while_halo_pre");
        Set(warning, "duration", "2.9");
        pugi::xml_node hit = Need(sequence, "Nodes/Node[@Type='2']/Track[@ParamId='7']").append_copy(pull);
        Set(hit, "time", "38.1");
        Set(hit, "filename", "Sounds/environment:island_sfx:alien_attack_while_halo");
        Set(hit, "duration", "1");
        // Island.Scout_Touch starts 9 s after that trigger and outlasts this sequence.
        // A track key cannot, so the first line starts 0.475 s early to end with it.
        pugi::xml_node touch = Need(sequence, "Nodes/Node[@Name='cine_1_barnes_jumping_aniObj']/Track[@ParamId='7']")
            .append_copy(Need(sequence, "Nodes/Node[@Type='2']/Track[@ParamId='7']/Key[@time='33.799995']"));
        Set(touch, "time", "37");
        Set(touch, "filename", "languages/dialog/island/jester_island_ab1_00026.mp2");
        Set(touch, "duration", "2.09");
        // Headless server evaluates just the authoritative position spline.
        pugi::xml_node flight = AddElement(m_flight, "Sequence", {{"Name", "coop_flight_path"}, {"Flags", "0"},
            {"StartTime", "0"}, {"EndTime", "50"}});
        pugi::xml_node path = Need(sequence, "Nodes/Node[@Name='cine_1_player_pos']");
        flight.append_child("Nodes").append_copy(path);
        // The co-op controller applies this shared path on all three processes.
        path.remove_child(Need(path, "Track[@ParamId='1']"));
    }

    void Select(const std::string& id)
    {
        if (m_selectedSet.insert(id).second)
            m_selected.push_back(id);
    }

    void SelectEntities()
    {
        // The whole mission plays on. Only what the co-op opening replaces stays out.
        for (pugi::xml_node entity : All(m_originalRoot, "Objects/Entity"))
        {
            // Rifles laid out in the level break a client's net stream as it joins.
            if (!In(Attr(entity, "EntityClass").c_str(), {"SpawnPoint", "FY71", "SCAR"}) &&
                !In(Attr(entity, "Name").c_str(), {"1st_Encounter_1", "2nd_Encounter_1", "2nd_Encounter_2"}))
                Select(Attr(entity, "EntityId"));
        }
    }

    pugi::xml_node OriginalEntity(const char* name, const char* entityClass)
    {
        pugi::xml_node found = One(m_originalRoot, std::string("Objects/Entity[@Name='") + name + "' and @EntityClass='" + entityClass + "']");
        if (!found)
            throw Failure(std::string("Kaynak iniş varlığı yok: ") + name);
        return found;
    }

    void BuildMission()
    {
        pugi::xml_node objects = Need(m_base.mission.document_element(), "Objects");
        // These two began as copies of source entities that now join the level.
        const char* const own[][2] = {{"CoopIslandEntry", "5302"}, {"CoopIslandRally", "5303"}};
        for (const auto& pair : own)
        {
            pugi::xml_node entity = Need(objects, std::string("Entity[@Name='") + pair[0] + "']");
            Set(entity, "EntityId", pair[1]);
            entity.remove_attribute("EntityGuid");
        }
        // The short mission moves from SandPit to the source's first beach.
        std::vector<double> beach;
        for (const std::string& part : Split(Attr(OriginalEntity("MissionObjective03", "MissionObjective"), "Pos"), ','))
            beach.push_back(Parse(part));
        if (beach.size() < 3)
            throw Failure("Kumsal konumu okunamadı.");
        for (int index = 1; index <= 4; ++index)
        {
            const double x = beach[0] + (index - 1) * 3, y = beach[1] - (index - 1) * 2;
            Set(Need(objects, "Entity[@Name='CoopSpawn" + std::to_string(index) + "']"), "Pos",
                Format(x) + "," + Format(y) + "," + Format(beach[2]));
        }
        Set(Need(objects, "Entity[@Name='CoopIslandEntryTarget']"), "Pos", Attr(OriginalEntity("MissionObjective03", "MissionObjective"), "Pos"));
        Set(Need(objects, "Entity[@Name='CoopIslandRally']"), "Pos", Attr(OriginalEntity("MissionObjective04", "MissionObjective"), "Pos"));
        const char* const patrols[] = {"1st_Encounter_1", "2nd_Encounter_1", "2nd_Encounter_2"};
        for (int index = 1; index <= 3; ++index)
        {
            pugi::xml_node patrol = OriginalEntity(patrols[index - 1], "Grunt");
            pugi::xml_node enemy = Need(objects, "Entity[@Name='CoopEnemy" + std::to_string(index) + "']");
            Set(enemy, "Pos", Attr(patrol, "Pos"));
            Set(enemy, "Rotate", Attr(patrol, "Rotate"));
            // The source graphs address this soldier by GUID and group.
            Set(enemy, "EntityGuid", Attr(patrol, "EntityGuid"));
            Set(enemy, "Archetype", Attr(patrol, "Archetype"));
            Set(Need(enemy, "Properties2"), "groupid", Attr(Need(patrol, "Properties2"), "groupid"));
            Set(Need(enemy, "Properties2"), "nVariation", Attr(Need(patrol, "Properties2"), "nVariation"));
        }
        for (int index = 1; index <= 4; ++index)
            Set(Need(objects, "Entity[@Name='CoopCheckpoint" + std::to_string(index) + "']"), "Pos",
                PlayerOffset(Attr(OriginalEntity(("2nd_Encounter_" + std::to_string((index - 1) % 2 + 1)).c_str(), "Grunt"), "Pos"), index));
        pugi::xml_node shore = OriginalEntity("Suit_menu_and_objectives", "AreaShape");
        pugi::xml_node shoreArea = Need(objects, "Entity[@Name='CoopIslandEntry']");
        Set(shoreArea, "Pos", Attr(shore, "Pos"));
        pugi::xml_node oldArea = Need(shoreArea, "Area");
        pugi::xml_node area = shoreArea.insert_copy_before(Need(shore, "Area"), oldArea);
        shoreArea.remove_child(oldArea);
        RemoveAll(Need(area, "Entities"));
        AddElement(objects, "Entity", {{"Name", "CoopEncounterApproach"}, {"EntityClass", "TagPoint"}, {"EntityId", "5301"},
            {"Pos", Attr(OriginalEntity("1st_Encounter_1_P0", "TagPoint"), "Pos")}});
        // The base keeps only SandPit's scenery, without its graphs.
        for (pugi::xml_node entity : All(objects, "Entity"))
            if (m_selectedSet.count(Attr(entity, "EntityId")))
                objects.remove_child(entity);
        // Decals, the distant cloud layer and the Vis areas are plain objects.
        for (pugi::xml_node object : All(m_originalRoot, "Objects/Object"))
            objects.append_copy(object);

        std::vector<std::string> ids = m_selected;
        std::stable_sort(ids.begin(), ids.end(), [](const std::string& a, const std::string& b) { return std::atoll(a.c_str()) < std::atoll(b.c_str()); });
        for (const std::string& id : ids)
        {
            pugi::xml_node original = m_byId.at(Lower(id));
            const std::string name = Attr(original, "Name");
            pugi::xml_node copy;
            if (Same(name.c_str(), "cine_1_Scout"))
            {
                // The flyby needs the source model, not a networked AI actor.
                copy = objects.append_copy(Need(m_originalRoot, "Objects/Entity[@Name='cine_6_scout_aniObj']"));
                for (const char* attribute : {"Name", "ParentId", "Pos", "Rotate", "Scale", "EntityId", "EntityGuid"})
                    Set(copy, attribute, Attr(original, attribute));
                Set(Need(copy, "Properties/Physics"), "bPhysicalize", "0");
                pugi::xml_node animation = Need(copy, "Properties/Animation");
                Set(animation, "Animation", "fly_slow");
                Set(animation, "bLoop", "1");
            }
            else
                copy = objects.append_copy(original);
            copy.remove_attribute("Layer");
            // A spec-gated entity exists only on peers at that spec (e_obj_quality), yet
            // every placed entity is a net object. A low-spec client's set then differs
            // from the server's ("Failed ReconfigureObject"), e.g. Island's DestroyableObject cans.
            copy.remove_attribute("MinSpec");
            for (pugi::xml_node graph : All(copy, "FlowGraph"))
            {
                if (!In(name.c_str(), {"FG_cine_0", "FG_cine_1", "ProximityTrigger_jump_out_of_plane", "Dev_Spawns", "Demo_logic"}))
                {
                    SplitSceneGraph(copy, objects);
                    SplitSceneTimedGraph(copy, objects);
                    SplitClientPresentation(copy, objects);
                    ConvertFlowGraph(graph);
                    // Contact's water landing hurt the first player, not the one who landed.
                    if (Same(name.c_str(), "Water_Splash") && !original.child("Area"))
                        DamageEnteringPlayers(graph, copy, {{Lower(Attr(copy, "EntityGuid")), name}}, false);
                }
                else
                    copy.remove_child(graph);
            }
            // Island shares names between a trigger and its shape; scripts look up the trigger.
            if (Same(name.c_str(), "Water_Splash") && original.child("Area"))
                Set(copy, "Name", "Water_Splash_Area");
            const std::string entityClass = Attr(original, "EntityClass");
            if (Same(entityClass.c_str(), "ProximityTrigger"))
                Set(Need(copy, "Properties"), "bOnlyLocalPlayer", "0");
        }
    }

    ZipReader& m_island;
    Level& m_base;
    pugi::xml_document m_original;
    pugi::xml_document m_movie;
    pugi::xml_document m_originalLevelData;
    pugi::xml_document m_intro;
    pugi::xml_document m_flight;
    pugi::xml_node m_originalRoot;
    std::unordered_map<std::string, pugi::xml_node> m_byGuid;
    std::unordered_map<std::string, pugi::xml_node> m_byId;
    std::vector<std::string> m_selected;
    std::unordered_set<std::string> m_selectedSet;
};

// Whole campaign missions ------------------------------------------------------

// Weapons the level lays out. Placed in the level they break a joining client's
// net stream, so the server spawns them once the level runs (items.xml).
const std::initializer_list<const char*> PlacedWeapons = {"FY71", "SCAR", "LAW", "DSG1", "Shotgun", "SOCOM", "SMG",
    "Hurricane", "GaussRifle", "TACGun", "AlienMount", "DebugGun", "C4"};
// Placed vehicle weapons with no vehicle: Harbor hangs an invisible one on a
// fighter prop that nothing fires. As a net object it breaks a client's join too.
const std::initializer_list<const char*> UnmountedWeapons = {"SideWinder", "SideWinder_AscMod"};

class CampaignBuilder : public CampaignGraphs
{
public:
    CampaignBuilder(ZipReader& source, ZipReader& gameData, ZipReader& voices)
        : CampaignGraphs(gameData, voices), m_source(source)
    {
    }

    void Build(const std::wstring& staging, const std::string& map)
    {
        pugi::xml_document mission, movie, levelData, levelInfo, items;
        Load(mission, m_source.Read("mission_mission0.xml"), "mission_mission0.xml");
        Load(movie, m_source.Read("moviedata.xml"), "moviedata.xml");
        Load(levelData, m_source.Read("leveldata.xml"), "leveldata.xml");
        Load(levelInfo, m_source.Read("levelinfo.xml"), "levelinfo.xml");
        pugi::xml_node root = mission.document_element();
        Set(root, "Script", "");
        Set(root, "MusicScript", "");
        pugi::xml_node objects = Need(root, "Objects");
        int maxId = 0;
        for (pugi::xml_node entity : All(root, "Objects/Entity"))
            maxId = std::max(maxId, std::atoi(Attr(entity, "EntityId").c_str()));
        // The co-op entities and the client graph holders come after the level's own.
        const int coopIds = (maxId / 1000 + 2) * 1000;
        m_nextClientGraphId = coopIds + 400;
        for (pugi::xml_node node : All(movie, "//Sequence/Nodes/Node[@EntityGUID and Track/@ParamId='4']"))
            m_sceneTriggers.insert(Attr(node, "EntityGUID"));

        pugi::xml_node startGraph;
        // Reckoning leaves several deck spawns enabled; its start graph spawns at SpawnPoint1.
        if (map == "CoopFleet")
            for (pugi::xml_node spawn : All(objects, "Entity[@EntityClass='SpawnPoint']/Properties"))
                Set(spawn, "bEnabled", "0");
        pugi::xml_node start = FindStart(objects, startGraph);
        const std::string startPos = Attr(start, "Pos");
        const std::string startRotate = Attr(start, "Rotate");
        if (map == "CoopAscension")
        {
            startGraph = Need(objects, "Entity[@Name='FG_cine_1_levelStart']");
            PrepareAscension(objects, coopIds);
        }
        if (map == "CoopTank")
            PrepareTankStart(objects, coopIds);
        if (map == "CoopCore")
            PrepareCore(objects);
        if (map == "CoopFleet")
            PrepareFleet(objects);
        PrepareEscorts(objects);
        GateTeamTriggers(objects, movie);
        std::unordered_map<std::string, std::string> entityNames;
        for (pugi::xml_node entity : All(objects, "Entity[@EntityGuid]"))
            entityNames[Lower(Attr(entity, "EntityGuid"))] = Attr(entity, "Name");
        pugi::xml_node placed = items.append_child("Items");
        // A weapon attached to another entity is a scene's prop, not a pickup: Ascension's
        // and Reckoning's openings hang them on a character's bone (CharacterAttachHelper).
        // Each client spawns its own there with the level's GUID, so the scene's movie
        // shows, hides and fires it as in the source.
        std::unordered_map<std::string, std::string> guidsById;
        for (pugi::xml_node entity : All(objects, "Entity[@EntityGuid]"))
            guidsById[Attr(entity, "EntityId")] = Attr(entity, "EntityGuid");
        m_sceneWeapons.clear();
        for (pugi::xml_node entity : All(objects, "Entity[@ParentId and @EntityGuid]"))
            if (In(Attr(entity, "EntityClass").c_str(), PlacedWeapons) && guidsById.count(Attr(entity, "ParentId")))
                m_sceneWeapons.insert(Attr(entity, "EntityGuid"));
        int weapons = 0;
        for (pugi::xml_node entity : Elements(objects))
        {
            if (!Same(entity.name(), "Entity"))
                continue;
            const std::string entityClass = Attr(entity, "EntityClass");
            if (In(entityClass.c_str(), UnmountedWeapons))
            {
                objects.remove_child(entity);
                continue;
            }
            if (In(entityClass.c_str(), PlacedWeapons) && m_sceneWeapons.count(Attr(entity, "EntityGuid")))
            {
                AddElement(placed, "Item", {{"Class", entityClass}, {"Name", Attr(entity, "Name")}, {"Pos", Attr(entity, "Pos")},
                    {"Rotate", Attr(entity, "Rotate")}, {"Scene", "1"}, {"Guid", Attr(entity, "EntityGuid")},
                    {"Parent", guidsById[Attr(entity, "ParentId")]}, {"Hidden", Attr(entity, "HiddenInGame") == "1" ? "1" : "0"}});
                objects.remove_child(entity);
                continue;
            }
            if (In(entityClass.c_str(), PlacedWeapons))
            {
                // The archetype holds the pickup's attachments (FY71_AS: assault scope), given
                // to whoever picks it up as in the source.
                pugi::xml_node item = AddElement(placed, "Item", {{"Class", entityClass}, {"Name", Attr(entity, "Name")},
                    {"Pos", Attr(entity, "Pos")}, {"Rotate", Attr(entity, "Rotate")}});
                if (!Attr(entity, "Archetype").empty())
                    Set(item, "Archetype", Attr(entity, "Archetype"));
                objects.remove_child(entity);
                ++weapons;
                continue;
            }
            entity.remove_attribute("Layer");
            // Preserve the source's cinematic models. A camera can leave a player
            // stand-in, so it needs its original full-body mesh for external views.
            if (Same(entityClass.c_str(), "AreaShape"))
                LowerAreaFloor(entity);
            // A spec-gated entity exists only on peers at that spec (e_obj_quality), yet
            // every placed entity is a net object. A low-spec client's set then differs
            // from the server's ("Failed ReconfigureObject"), e.g. Ascension's explosions.
            entity.remove_attribute("MinSpec");
            if (Same(entityClass.c_str(), "SpawnPoint"))
            {
                // The level's start graph hangs on its spawn point. The team spawns
                // at the co-op points; the graph starts when the team is in.
                if (!entity.child("FlowGraph"))
                {
                    objects.remove_child(entity);
                    continue;
                }
                const bool first = entity == start;
                Set(entity, "EntityClass", "AreaTrigger");
                entity.remove_child("Properties");
                Set(entity.prepend_child("Properties"), "bEnabled", "0");
                for (pugi::xml_node graph : All(entity, "FlowGraph"))
                    for (pugi::xml_node node : All(graph, "Nodes/Node[@Class='entity:SpawnPoint' and not(@EntityGUID)]"))
                    {
                        if (first)
                        {
                            // It spawns the team itself; the level's own Start no longer feeds it.
                            Set(node, "Class", "Coop:TeamStart");
                            node.remove_child("Inputs");
                            for (pugi::xml_node edge : All(graph, "Edges/Edge[@nodeIn='" + Attr(node, "Id") + "']"))
                                edge.parent().remove_child(edge);
                            continue;
                        }
                        const std::string id = Attr(node, "Id");
                        node.parent().remove_child(node);
                        RemoveEdges(graph, "Edges/Edge", id);
                    }
            }
            for (pugi::xml_node graph : All(entity, "FlowGraph"))
            {
                // The server equips the team; these act on a single local player.
                // The spawn points are gone; only the start graph's own node stays.
                const bool equipsTeam = entity == startGraph || (map == "CoopTank" && Attr(entity, "Name") == "Mission_logic");
                const bool temporaryInventory = !equipsTeam && One(graph, "Nodes/Node[@Class='Inventory:RestorePlayerInventory']");
                if (equipsTeam)
                    EquipTeamWhenGraphDoes(graph);
                // A graph that only takes the items, with no restore of its own,
                // disarms the team for good (Awakening's capture by Kyong).
                if (!equipsTeam && !One(graph, "Nodes/Node[@Class='Inventory:RestorePlayerInventory' or (@Class='Inventory:AddEquipPack' and not(@EntityGUID_64))]"))
                    for (pugi::xml_node node : All(graph, "Nodes/Node[@Class='Inventory:RemoveAllItems']"))
                        Set(node, "Class", "Coop:RemoveAllItems");
                // The team keeps its own inventory through a temporary SP store/restore.
                // Preserve the activation chain: its Done can link and lock the player
                // in a scene, or restore physics after it (Reckoning's suit chair).
                if (temporaryInventory)
                    for (pugi::xml_node node : All(graph, "Nodes/Node[@Class='Inventory:StorePlayerInventory']"))
                        BypassInventory(graph, node, "Trigger");
                RecycleAmbientFlights(graph);
                DamageEnteringPlayers(graph, entity, entityNames);
                // Paradise Lost: Barnes freezing to death shut the level's exit and failed the
                // mission; a team restart cannot thaw him. His suit energy check no longer kills him.
                if (map == "CoopIce")
                    for (pugi::xml_node edge : All(graph, "Edges/Edge[@nodeOut='1390' and @portOut='true' and @nodeIn='2457']"))
                        if (Same(Attr(One(graph, "Nodes/Node[@Id='2457']"), "Class").c_str(), "Logic:Once"))
                        {
                            edge.parent().remove_child(edge);
                            std::printf("CoopIce: Barnes freeze death link removed\n");
                        }
                // Exodus: a player leaving the fight failed the mission, and its dialog took the
                // marines away for good (their jeeps then never unlock). The team plays on.
                if (map == "CoopSphere" && Same(Attr(entity, "Name").c_str(), "AB1_PlayerDeserts"))
                    for (pugi::xml_node area : All(graph, "Nodes/Node[@Class='entity:AreaTrigger' or @Class='entity:ProximityTrigger']"))
                        RemoveEdges(graph, "Edges/Edge", Attr(area, "Id"));
                for (pugi::xml_node node : All(graph, "Nodes/Node"))
                    // The rules equip the team with the level's starting pack.
                    // A pack given to a soldier (Reckoning's marine) stays.
                    if (!(Same(Attr(node, "Class").c_str(), "Inventory:AddEquipPack") && node.attribute("EntityGUID_64")) &&
                        In(Attr(node, "Class").c_str(), {"Inventory:RemoveAllItems", "Inventory:AddEquipPack", "Inventory:RestorePlayerInventory",
                            "entity:SpawnPoint"}) || (entity == startGraph && In(Attr(node, "Class").c_str(), {"Inventory:AddItem", "Inventory:AddAmmo"})))
                    {
                        if (temporaryInventory)
                            BypassInventory(graph, node, Same(Attr(node, "Class").c_str(), "Inventory:RemoveAllItems") ? "Activate" : "Trigger");
                        else
                        {
                            const std::string id = Attr(node, "Id");
                            node.parent().remove_child(node);
                            RemoveEdges(graph, "Edges/Edge", id);
                        }
                    }
                StartScenesWithTeam(graph);
                SplitLocalEffects(entity, objects);
                SplitSceneGraph(entity, objects);
                SplitSceneTimedGraph(entity, objects);
                SplitClientPresentation(entity, objects);
                ConvertFlowGraph(graph);
            }
            // A server has no local player: either player triggers it (Assault's meet-Bradley scene).
            if ((Same(entityClass.c_str(), "ProximityTrigger") || Same(entityClass.c_str(), "AreaTrigger")) &&
                !m_localTriggers.count(Lower(Attr(entity, "EntityGuid"))))
                Set(Need(entity, "Properties"), "bOnlyLocalPlayer", "0");
        }
        // One spawn per player beside the level's start and ahead of it, never
        // behind: Exodus starts at the edge of the frozen zone it faces away
        // from. Without a rotation this is +x and +y. The rules move a blocked one.
        const std::vector<std::string> origin = Split(startPos, ',');
        if (origin.size() != 3)
            throw Failure("Başlangıç konumu okunamadı.");
        double yaw = 0;
        if (!startRotate.empty())
        {
            const std::vector<std::string> q = Split(startRotate, ',');
            if (q.size() != 4)
                throw Failure("Başlangıç yönü okunamadı.");
            yaw = 2 * std::atan2(Parse(q[3]), Parse(q[0]));
        }
        const double rightX = std::cos(yaw), rightY = std::sin(yaw), forwardX = -std::sin(yaw), forwardY = std::cos(yaw);
        for (int spawn = 1; spawn <= 4; ++spawn)
        {
            const double side = ((spawn - 1) % 2) * 1.5, ahead = ((spawn - 1) / 2) * 1.5;
            const double x = Parse(origin[0]) + side * rightX + ahead * forwardX, y = Parse(origin[1]) + side * rightY + ahead * forwardY;
            pugi::xml_node entity = AddElement(objects, "Entity", {{"Name", "CoopSpawn" + std::to_string(spawn)},
                {"EntityClass", "SpawnPoint"}, {"EntityId", std::to_string(coopIds + 100 + spawn)},
                {"Pos", Format(x) + "," + Format(y) + "," + origin[2]}});
            if (!startRotate.empty())
                Set(entity, "Rotate", startRotate);
            AddElement(entity, "Properties", {{"bEnabled", spawn <= 2 ? "1" : "0"}, {"teamName", ""}});
        }
        Set(levelInfo.document_element(), "Name", map);
        Set(Need(levelData.document_element(), "LevelInfo"), "Name", map);
        // A scene's Disable/Enable hides an actor and its physics; on a client alone that breaks
        // the actor's net stream. The server runs these (CCoopSceneEvents); clients find no handler.
        std::unordered_map<std::string, std::string> classes;
        for (pugi::xml_node entity : All(root, "Objects/Entity[@EntityGuid]"))
            classes[Lower(Attr(entity, "EntityGuid"))] = Attr(entity, "EntityClass");
        for (pugi::xml_node node : All(movie, "//Sequence/Nodes/Node[@EntityGUID]"))
        {
            const auto entityClass = classes.find(Lower(Attr(node, "EntityGUID")));
            if (entityClass == classes.end() ||
                !In(entityClass->second.c_str(), {"Grunt", "Civilian", "Trooper", "Scout", "Hunter", "Observer", "Alien"}))
                continue;
            for (pugi::xml_node key : All(node, "Track[@ParamId='4']/Key[@event]"))
                Set(key, "event", "Coop:" + Attr(key, "event"));
        }
        WriteLevelPak(m_source, staging + L"\\level.pak", {{"mission_mission0.xml", Save(mission)}, {"leveldata.xml", Save(levelData)},
            {"levelinfo.xml", Save(levelInfo)}, {"moviedata.xml", Save(movie)}});
        WriteFile(staging + L"\\items.xml", Save(items));
        WriteFile(staging + L"\\dialogs.xml", BuildDialogs(Lower(map.substr(4))));
        pugi::xml_document tokens;
        pugi::xml_node tokenList = tokens.append_child("Tokens");
        for (const std::string& token : m_clientTokens) AddElement(tokenList, "Token", {{"Name", token}});
        WriteFile(staging + L"\\clienttokens.xml", Save(tokens));
        Print("%s: %d silah sunucuya.", map.c_str(), weapons);
    }

private:
    // The level's start: its enabled spawn point, whose own graph starts the level.
    // Awakening enables none; its start graphs spawn the player at a disabled one.
    // There, the graph that also equips the player is the start graph, and each
    // of those spawns waits for the team (the opening fade, the equipment).
    static pugi::xml_node FindStart(pugi::xml_node objects, pugi::xml_node& startGraph)
    {
        // Exodus and Paradise Lost leave every section's spawn point enabled.
        // Single player spawns at CGameRules::GetFirstSpawnLocation, whose list
        // is sorted by entity name (strcmp): SpawnPoint1, the level's opening.
        // Later sections' graphs set their own story state (Paradise Lost's
        // SpawnPoint2 starts Prophet's suit malfunction after his rescue).
        pugi::xml_node start;
        for (pugi::xml_node spawn : All(objects, "Entity[@EntityClass='SpawnPoint' and Properties/@bEnabled='1']"))
            if (!start || strcmp(Attr(spawn, "Name").c_str(), Attr(start, "Name").c_str()) < 0)
                start = spawn;
        if (start)
        {
            startGraph = start;
            return start;
        }
        for (pugi::xml_node entity : Elements(objects))
            for (pugi::xml_node graph : All(entity, "FlowGraph"))
                for (pugi::xml_node spawn : All(graph, "Nodes/Node[@Class='entity:SpawnPoint' and @EntityGUID_64]"))
                {
                    pugi::xml_node edges = graph.child("Edges");
                    bool fromStart = false;
                    for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + Attr(spawn, "Id") + "' and @portIn='Spawn']"))
                    {
                        pugi::xml_node source = One(graph, "Nodes/Node[@Id='" + Attr(edge, "nodeOut") + "']");
                        fromStart = fromStart || (Same(Attr(source, "Class").c_str(), "Start") && Attr(source.child("Inputs"), "InGame") == "1");
                    }
                    if (!fromStart)
                        continue;
                    pugi::xml_node target = Need(objects, "Entity[@EntityClass='SpawnPoint' and @EntityGuid='" + Attr(spawn, "EntityGUID_64") + "']");
                    if (start && start != target)
                        throw Failure("Bölümün birden çok başlangıç noktası var.");
                    start = target;
                    if (One(graph, "Nodes/Node[@Class='Inventory:AddEquipPack' or @Class='Inventory:RestorePlayerInventory']"))
                        startGraph = entity;
                    // The source spawns the player here; the co-op spawn waits for the team.
                    Set(spawn, "Class", "Coop:TeamStart");
                    spawn.remove_attribute("EntityGUID");
                    spawn.remove_attribute("EntityGUID_64");
                    spawn.remove_child("Inputs");
                    for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + Attr(spawn, "Id") + "']"))
                        edges.remove_child(edge);
                }
        if (!start)
            throw Failure("Bölümün başlangıç noktası bulunamadı.");
        if (!startGraph)
            startGraph = start;
        return start;
    }

    // Keep Ascension's opening, then hand each player a preloaded pilot seat.
    // The original VTOL remains the source graphs' target for allied AI.
    static void PrepareAscension(pugi::xml_node objects, int coopIds)
    {
        pugi::xml_node original = Need(objects, "Entity[@Name='Player_VTOL']");
        for (int i = 2; i <= 4; ++i)
        {
            pugi::xml_node copy = objects.append_copy(original);
            Set(copy, "Name", "CoopVTOL" + std::to_string(i));
            Set(copy, "EntityId", std::to_string(coopIds + 300 + i));
            Set(copy, "EntityGuid", "C001C001C001001" + std::to_string(i));
            Set(copy, "HiddenInGame", "1");
            Set(copy, "Pos", Format(575 + (i - 1) * 45) + ",339,360");
        }
        pugi::xml_node graph = Need(objects, "Entity[@Name='AB1_Mission_Start']/FlowGraph");
        pugi::xml_node enter = Need(graph, "Nodes/Node[@Id='7' and @Class='Vehicle:Enter']");
        Set(enter, "Class", "Coop:StartVTOL");
        enter.remove_child("Inputs");
        for (pugi::xml_node edge : All(graph, "Edges/Edge[@nodeIn='7' and @portIn!='sink']"))
            edge.parent().remove_child(edge);
        // The authored damaged start and slow repair apply to every aircraft.
        for (int i = 2; i <= 4; ++i)
            for (const char* id : {"69", "104"})
            {
                const std::string next = std::to_string(6000 + i * 10 + std::atoi(id));
                pugi::xml_node copy = graph.child("Nodes").append_copy(Need(graph, std::string("Nodes/Node[@Id='") + id + "']"));
                Set(copy, "Id", next);
                copy.remove_attribute("EntityGUID");
                Set(copy, "EntityGUID_64", "C001C001C001001" + std::to_string(i));
                for (pugi::xml_node edge : All(graph, std::string("Edges/Edge[@nodeIn='") + id + "']"))
                    Set(graph.child("Edges").append_copy(edge), "nodeIn", next);
            }
        // The opening's pack lives on a separate graph from its enabled spawn.
        // It too must wait for the team (and equip every player).
        pugi::xml_node opening = Need(objects, "Entity[@Name='FG_cine_1_levelStart']/FlowGraph");
        pugi::xml_node start = Need(opening, "Nodes/Node[@Id='1' and @Class='Start']");
        Set(start, "Class", "Coop:TeamStart");
        start.remove_child("Inputs");
        // Feed the expanding sphere's original radius to the fleet. Its one
        // local-player damage/fade chain is replaced by per-aircraft checks.
        pugi::xml_node sphere = Need(objects, "Entity[@Name='Moving_Sphere']/FlowGraph");
        Set(Need(sphere, "Nodes/Node[@Id='11']"), "Class", "Coop:VTOLSphere");
        for (pugi::xml_node edge : All(sphere, "Edges/Edge[@nodeOut='11']"))
            edge.parent().remove_child(edge);
        // Frost/color now depend on each pilot's own distance from the shared
        // sphere. Do not also run the old Player_VTOL-only local effects graph.
        for (const char* id : {"15", "134"})
        {
            sphere.child("Nodes").remove_child(Need(sphere, std::string("Nodes/Node[@Id='") + id + "']"));
            RemoveEdges(sphere, "Edges/Edge", id);
        }
        // The source's water trigger damages Player_VTOL regardless of which
        // aircraft entered. Vehicle physics already applies water destruction.
        pugi::xml_node water = Need(objects, "Entity[@Name='Vtol_CrashsIntoWater_Trigger']/FlowGraph");
        for (pugi::xml_node edge : All(water, "Edges/Edge[@nodeIn='52']"))
            edge.parent().remove_child(edge);
        // Ascension's SP exit relies on the game's implicit inventory carry.
        // The co-op map change stores every player's own inventory explicitly.
        pugi::xml_node end = Need(objects, "Entity[@Name='AB6_Mission_End_Trigger']/FlowGraph");
        AddElement(end.child("Nodes"), "Node", {{"Id", "6000"}, {"Class", "Coop:StoreInventory"}});
        for (pugi::xml_node edge : All(end, "Edges/Edge[@nodeIn='3' and @portIn='Trigger']"))
        {
            Set(edge, "nodeIn", "6000");
            Set(edge, "portIn", "Trigger");
        }
        AddElement(end.child("Edges"), "Edge", {{"nodeOut", "6000"}, {"portOut", "Done"}, {"nodeIn", "3"}, {"portIn", "Trigger"}, {"enabled", "1"}});
    }

    // Onslaught starts in a tank, rather than at a spawn graph or in a movie.
    // Its second seat belongs to the other player; the original NPC must not
    // race that player for the seat. The rest of the convoy stays untouched.
    static void PrepareTankStart(pugi::xml_node objects, int coopIds)
    {
        pugi::xml_node graph = Need(objects, "Entity[@Name='Mission_logic']/FlowGraph");
        pugi::xml_node nodes = Need(graph, "Nodes");
        pugi::xml_node edges = Need(graph, "Edges");
        pugi::xml_node enter = Need(nodes, "Node[@Id='122' and @Class='Vehicle:Enter']");
        Set(enter, "Class", "Coop:EnterTeamVehicle");
        // Preload the reserve with the level, so its seat weapons are bound on
        // every peer before anyone enters. It stays hidden for a two-player team.
        pugi::xml_node original = Need(objects, "Entity[@Name='AB1_player_start_tank']");
        pugi::xml_node reserve = objects.append_copy(original);
        Set(reserve, "Name", "CoopTeamVehicle2");
        Set(reserve, "EntityId", std::to_string(coopIds + 300));
        Set(reserve, "EntityGuid", "C001C001C0010002");
        Set(reserve, "HiddenInGame", "1");
        const std::vector<std::string> pos = Split(Attr(original, "Pos"), ',');
        Set(reserve, "Pos", Format(Parse(pos[0]) - 12) + "," + pos[1] + "," + pos[2]);
        int nextId = 0;
        for (pugi::xml_node node : Elements(nodes)) nextId = std::max(nextId, std::atoi(Attr(node, "Id").c_str()));
        const std::string reserveId = std::to_string(nextId + 1);
        AddElement(nodes, "Node", {{"Id", reserveId}, {"Class", "Entity:EntityId"}, {"EntityGUID_64", "C001C001C0010002"}});
        AddElement(edges, "Edge", {{"nodeIn", "122"}, {"nodeOut", reserveId}, {"portIn", "ReserveVehicleId"}, {"portOut", "Id"}, {"enabled", "1"}});
        for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='122' and @portIn='entityId']"))
            edges.remove_child(edge);
        for (const char* id : {"628", "964"})
        {
            pugi::xml_node start = Need(nodes, std::string("Node[@Id='") + id + "' and @Class='Start']");
            Set(start, "Class", "Coop:TeamStart");
            start.remove_child("Inputs");
        }
        pugi::xml_node gunner = Need(nodes, "Node[@Id='2709' and @Class='Vehicle:Enter']");
        nodes.remove_child(gunner);
        RemoveEdges(edges, "Edge", "2709");
        objects.remove_child(Need(objects, "Entity[@Name='AB1_player_start_tank_gunner']"));
    }

    // Remove a local-player inventory operation without cutting off its successors.
    static void BypassInventory(pugi::xml_node graph, pugi::xml_node node, const char* activate)
    {
        const std::string id = Attr(node, "Id");
        pugi::xml_node edges = graph.child("Edges");
        for (pugi::xml_node incoming : All(edges, "Edge[@nodeIn='" + id + "']"))
            if (Same(Attr(incoming, "portIn").c_str(), activate))
                for (pugi::xml_node outgoing : All(edges, "Edge[@nodeOut='" + id + "' and @portOut='Done']"))
                {
                    pugi::xml_node edge = edges.append_copy(outgoing);
                    Set(edge, "nodeOut", Attr(incoming, "nodeOut"));
                    Set(edge, "portOut", Attr(incoming, "portOut"));
                    if (Attr(incoming, "enabled") == "0") Set(edge, "enabled", "0");
                }
        node.parent().remove_child(node);
        RemoveEdges(graph, "Edges/Edge", id);
    }

    // Some starts equip the player only after the opening scene (Harbor waits for
    // cine_1_playerfree). Whatever enters the equipment chain from outside it then
    // equips the team (Coop:TeamEquip); before that the team is empty-handed.
    static void EquipTeamWhenGraphDoes(pugi::xml_node graph)
    {
        static const std::initializer_list<const char*> Chain = {"Inventory:RemoveAllItems", "Inventory:AddEquipPack",
            "Inventory:RestorePlayerInventory"};
        pugi::xml_node nodes = graph.child("Nodes");
        pugi::xml_node edges = graph.child("Edges");
        auto classOf = [&](const std::string& id) { return Attr(One(nodes, "Node[@Id='" + id + "']"), "Class"); };
        std::vector<pugi::xml_node> entries;
        for (pugi::xml_node edge : Elements(edges))
            if (In(classOf(Attr(edge, "nodeIn")).c_str(), Chain) && !In(classOf(Attr(edge, "nodeOut")).c_str(), Chain) &&
                !Same(classOf(Attr(edge, "nodeOut")).c_str(), "Start") && !Same(classOf(Attr(edge, "nodeOut")).c_str(), "Game:LocalPlayer"))
                entries.push_back(edge);
        if (entries.empty())
            return;
        int nextId = 0;
        for (pugi::xml_node node : Elements(nodes))
            nextId = std::max(nextId, std::atoi(Attr(node, "Id").c_str()));
        const std::string id = std::to_string(nextId + 1);
        AddElement(nodes, "Node", {{"Id", id}, {"Class", "Coop:TeamEquip"}, {"pos", "0,0,0"}});
        for (pugi::xml_node edge : entries)
        {
            Set(edge, "nodeIn", id);
            Set(edge, "portIn", "Equip");
        }
        // Keep what follows the equipment chain (Tank loads 50 cannon shells).
        // The source's terminal Done now comes from the team's equipment step.
        for (pugi::xml_node edge : Elements(edges))
            if (In(classOf(Attr(edge, "nodeOut")).c_str(), Chain) && !In(classOf(Attr(edge, "nodeIn")).c_str(), Chain) &&
                Same(Attr(edge, "portOut").c_str(), "Done"))
            {
                Set(edge, "nodeOut", id);
                Set(edge, "portOut", "Done");
            }
    }

    template <class Match>
    static bool Reaches(pugi::xml_node nodes, pugi::xml_node edges, pugi::xml_node start, bool actions, Match match)
    {
        std::vector<std::string> open = {Attr(start, "Id")};
        std::unordered_set<std::string> seen(open.begin(), open.end());
        while (!open.empty())
        {
            const std::string id = open.back();
            open.pop_back();
            for (pugi::xml_node edge : All(edges, "Edge[@nodeOut='" + id + "']"))
            {
                if (actions && Same(Attr(edge, "portIn").c_str(), "Reset"))
                    continue;
                pugi::xml_node target = One(nodes, "Node[@Id='" + Attr(edge, "nodeIn") + "']");
                const std::string targetClass = Attr(target, "Class");
                if (match(targetClass, Attr(edge, "portIn")))
                    return true;
                if ((In(targetClass.c_str(), {"Logic:Any", "Logic:Once", "Time:Delay"}) || (actions && targetClass.compare(0, 3, "AI:") == 0)) &&
                    seen.insert(Attr(target, "Id")).second)
                    open.push_back(Attr(target, "Id"));
            }
        }
        return false;
    }

    // A Start that opens a scene, or talks to the player (Exodus' marines waving the
    // team in, through their AI actions), would play it on the server before anyone
    // has joined or the lobby is ready; it waits for the team instead (Coop:TeamStart).
    static void StartScenesWithTeam(pugi::xml_node graph)
    {
        pugi::xml_node nodes = graph.child("Nodes");
        pugi::xml_node edges = graph.child("Edges");
        for (pugi::xml_node start : All(nodes, "Node[@Class='Start']"))
        {
            if (Attr(start.child("Inputs"), "InGame") != "1")
                continue;
            // A scene, through the logic that passes the Start on.
            bool scene = Reaches(nodes, edges, start, false, [](const std::string& target, const std::string& port) {
                return Same(target.c_str(), "Animations:PlaySequence") && Same(port.c_str(), "Trigger");
            });
            // A dialog, also once the NPCs' actions the Start orders are done; not through
            // a node the Start only resets (Paradise Lost's later lines).
            scene = scene || Reaches(nodes, edges, start, true, [](const std::string& target, const std::string& port) {
                return In(target.c_str(), {"Dialog:PlayDialog", "Coop:PlayDialog"}) && Same(port.c_str(), "Play");
            });
            if (!scene)
                continue;
            Set(start, "Class", "Coop:TeamStart");
            start.remove_child("Inputs");
        }
    }

    // Reckoning: its later pack, the per-player deck maps.
    // The source's escort rules (smart object class Escorter_NPC) serve the AI system's one
    // player. The server runs them for the team instead (Coop:Escort), so the escort keeps
    // only its archetype's class; its states stay, which the graphs set and ask.
    void PrepareEscorts(pugi::xml_node objects)
    {
        for (pugi::xml_node entity : All(objects, "Entity[Properties2[contains(@soclasses_SmartObjectClass,'Escorter_NPC')]]"))
        {
            const std::string path = "Entity/FlowGraph[not(@MultiPlayer='ClientOnly')]/Nodes/Node[@EntityGUID_64='" + Attr(entity, "EntityGuid") + "']";
            pugi::xml_node user = objects.select_node(path.c_str()).node();
            if (!user)
                continue;
            Set(entity.child("Properties2"), "soclasses_SmartObjectClass", "Actor");
            int id = 0;
            for (pugi::xml_node node : Elements(user.parent()))
                id = std::max(id, std::atoi(Attr(node, "Id").c_str()));
            pugi::xml_node escort = user.parent().append_child("Node");
            Set(escort, "Id", std::to_string(id + 1));
            Set(escort, "Class", "Coop:Escort");
            for (const char* attribute : {"EntityGUID", "EntityGUID_64"})
                Set(escort, attribute, Attr(user, attribute));
        }
    }

    static void PrepareCore(pugi::xml_node objects)
    {
        // Core's AB2_Zero_G_Effects has a suit-mode/QS-QL refresh loop (880 -> 881 -> 882 -> 883)
        // meant to keep VolumetricScattering and DepthOfField alive once Zero-G begins, matching
        // AB8_cine_lightsequence_HUD. The source wired Start to unpause 883 immediately with
        // VolumetricScattering Enabled=1, covering the opening cave in hazy Zero-G fog from frame 0.
        // Start paused and unpause only when AB2_Zero_G_Effects (772) fires on Zero-G entry.
        pugi::xml_node zeroG = Need(objects, "Entity[@Name='AB2_Zero_G_Effects']/FlowGraph");
        Set(Need(Need(zeroG, "Nodes/Node[@Id='758' and @Class='Image:VolumetricScattering']"), "Inputs"), "Enabled", "0");
        Set(Need(Need(zeroG, "Nodes/Node[@Id='883' and @Class='Time:Time']"), "Inputs"), "paused", "1");
        Set(Need(zeroG, "Edges/Edge[@nodeOut='881' and @nodeIn='882' and @portIn='false']"), "portIn", "true");
        AddElement(Need(zeroG, "Edges"), "Edge", {{"nodeIn", "882"}, {"nodeOut", "772"}, {"portIn", "false"}, {"portOut", "out"}, {"enabled", "1"}});
    }

    void PrepareFleet(pugi::xml_node objects)
    {
        // After the bridge scene the source swaps the player's items for Player_Fleet_P2.
        pugi::xml_node start = Need(objects, "Entity[@Name='FG_StartStuff']/FlowGraph");
        pugi::xml_node pack = Need(start, "Nodes/Node[@Id='595' and @Class='Inventory:AddEquipPack']");
        Set(pack, "Class", "Coop:EquipPack");
        RemoveEdges(start, "Edges/Edge[@portIn='entityId']", "595");
        for (pugi::xml_node edge : All(start, "Edges/Edge[@nodeOut='595' and @nodeIn='2361']"))
            edge.parent().remove_child(edge);
        // The deck map follows each player's own deck: the graph runs on every
        // client, for its own player only.
        pugi::xml_node miniMap = Need(objects, "Entity[@Name='FG_MiniMap']/FlowGraph");
        Set(miniMap, "MultiPlayer", "ClientOnly");
        for (pugi::xml_node trigger : All(miniMap, "Nodes/Node[@Class='entity:AreaTrigger']"))
        {
            const std::string guid = Attr(trigger, "EntityGUID_64");
            m_localTriggers.insert(Lower(guid));
            Set(Need(Need(objects, "Entity[@EntityGuid='" + guid + "']"), "Properties"), "bOnlyLocalPlayer", "1");
        }
    }

    // An ignored, perception-disabled actor that respawns after a timed Kill is
    // an ambient flyby, not a combat wave. Let its selected path finish and recycle
    // it there: a wall-clock Kill otherwise drops it in mid-flight near the team.
    // Match the graph's topology, so this applies to any campaign and actor name.
    static void RecycleAmbientFlights(pugi::xml_node graph)
    {
        pugi::xml_node nodes = graph.child("Nodes"), edges = graph.child("Edges");
        int nextId = 0;
        for (pugi::xml_node node : Elements(nodes))
            nextId = std::max(nextId, std::atoi(Attr(node, "Id").c_str()));
        auto byId = [&](const std::string& id) { return One(nodes, "Node[@Id='" + id + "']"); };
        for (pugi::xml_node spawner : All(nodes, "Node[starts-with(@Class,'entity:')]"))
        {
            const std::string id = Attr(spawner, "Id");
            std::vector<pugi::xml_node> paths, deaths;
            pugi::xml_node timer;
            bool ignored = false, perception = false;
            for (pugi::xml_node edge : All(edges, "Edge[@nodeOut='" + id + "' and @portOut='Spawned' and not(@enabled='0')]"))
            {
                pugi::xml_node target = byId(Attr(edge, "nodeIn"));
                const std::string type = Attr(target, "Class"), port = Attr(edge, "portIn");
                if (type == "AI:AIIgnore" && port == "Ignore") ignored = true;
                if (type == "AI:PerceptionScale" && port == "Trigger" &&
                    Attr(target.child("Inputs"), "Scale") == "0" && Attr(target.child("Inputs"), "Audio") == "0")
                    perception = true;
                if (type == "AI:AIFollowPathSpeedStance" && port == "entityId") paths.push_back(target);
                if (In(type.c_str(), {"Time:Delay", "Time:RandomDelay"}) && Same(port.c_str(), "In"))
                {
                    const std::string tid = Attr(target, "Id");
                    const auto inputs = All(edges, "Edge[@nodeIn='" + tid + "' and not(@enabled='0')]");
                    const auto outputs = All(edges, "Edge[@nodeOut='" + tid + "' and not(@enabled='0')]");
                    if (inputs.size() == 1 && outputs.size() == 1 && Attr(outputs[0], "nodeIn") == id &&
                        Attr(outputs[0], "portIn") == "Kill") timer = target;
                }
            }
            if (!ignored || !perception || !timer || paths.empty()) continue;
            deaths = All(edges, "Edge[@nodeOut='" + id + "' and @portOut='Dead' and not(@enabled='0')]");
            // Confirm that Dead leads back to this same spawner through only
            // delays and routing logic; one-shot story deaths retain their timing.
            std::vector<std::string> open;
            for (pugi::xml_node edge : deaths) open.push_back(Attr(edge, "nodeIn"));
            std::unordered_set<std::string> seen;
            bool respawns = false;
            while (!open.empty())
            {
                const std::string current = open.back();
                open.pop_back();
                if (!seen.insert(current).second || !In(Attr(byId(current), "Class").c_str(),
                    {"Time:Delay", "Time:RandomDelay", "Logic:Any", "Logic:Blocker"})) continue;
                for (pugi::xml_node edge : All(edges, "Edge[@nodeOut='" + current + "' and not(@enabled='0')]"))
                {
                    if (Attr(edge, "nodeIn") == id && Attr(edge, "portIn") == "Spawn") respawns = true;
                    else if (In(Attr(edge, "portIn").c_str(), {"In", "in", "in1", "in2", "in3", "in4"}))
                        open.push_back(Attr(edge, "nodeIn"));
                }
            }
            if (!respawns) continue;
            const std::string recycle = std::to_string(++nextId), tid = Attr(timer, "Id");
            AddElement(nodes, "Node", {{"Id", recycle}, {"Class", "Coop:RecycleActor"}, {"pos", "0,0,0"}});
            AddElement(edges, "Edge", {{"nodeOut", id}, {"portOut", "Spawned"}, {"nodeIn", recycle},
                {"portIn", "Actor"}, {"enabled", "1"}});
            for (pugi::xml_node path : paths)
                AddElement(edges, "Edge", {{"nodeOut", Attr(path, "Id")}, {"portOut", "succeed"}, {"nodeIn", recycle},
                    {"portIn", "Trigger"}, {"enabled", "1"}});
            for (pugi::xml_node edge : deaths)
            {
                pugi::xml_node copy = edges.append_copy(edge);
                Set(copy, "nodeOut", recycle);
                Set(copy, "portOut", "Done");
            }
            for (pugi::xml_node edge : All(edges, "Edge[@nodeIn='" + tid + "' or @nodeOut='" + tid + "']"))
                edges.remove_child(edge);
            nodes.remove_child(timer);
        }
    }

    // A player trigger that shuts the way behind the player (an AnimDoor closes, a
    // hidden wall appears, also once a moving door arrives) or that sends off the
    // platform it lies on (Reckoning's deck lift and weapons elevator) would leave the
    // rest of the team behind (Core's hatches and gates, Awakening's escape lift). A
    // one-shot ProximityTrigger fires once every living player has reached it; an
    // AreaTrigger is occupied while all of them are in it.
    static void GateTeamTriggers(pugi::xml_node objects, pugi::xml_node movie)
    {
        std::unordered_map<std::string, pugi::xml_node> byGuid;
        for (pugi::xml_node entity : All(objects, "Entity[@EntityGuid]"))
            byGuid[Lower(Attr(entity, "EntityGuid"))] = entity;
        // What each sequence moves: entities whose position track has more than one value.
        std::unordered_map<std::string, std::vector<std::string>> moves;
        for (pugi::xml_node sequence : All(movie, "//Sequence"))
            for (pugi::xml_node node : All(sequence, "Nodes/Node[@EntityGUID]"))
            {
                std::unordered_set<std::string> values;
                for (pugi::xml_node key : All(node, "Track[@ParamId='1']/Key"))
                    values.insert(Attr(key, "value"));
                if (values.size() > 1)
                    moves[Lower(Attr(sequence, "Name"))].push_back(Lower(Attr(node, "EntityGUID")));
            }
        auto shuts = [&](pugi::xml_node node, const std::string& port, pugi::xml_node nodes, pugi::xml_node edges,
                         std::unordered_set<std::string>& placed) {
            const auto found = byGuid.find(Lower(Attr(node, "EntityGUID_64")));
            if (found == byGuid.end()) return false;
            const std::string targetClass = Attr(found->second, "EntityClass");
            if (In(targetClass.c_str(), {"AnimDoor", "Door"}))
                return In(port.c_str(), {"Close", "Lock"});
            // A hinged BasicEntity door rotated to a closed tagpoint (Reckoning's reactor room door).
            if (Same(Attr(node, "Class").c_str(), "Movement:RotateEntityTo") && Same(port.c_str(), "Start") &&
                Same(targetClass.c_str(), "BasicEntity"))
            {
                pugi::xml_node properties = found->second.child("Properties");
                pugi::xml_node physics = properties.child("Physics");
                if (Lower(Attr(properties, "object_Model")).find("door") == std::string::npos ||
                    Attr(physics, "bPhysicalize") != "1" || Attr(physics, "bRigidBody") == "1")
                    return false;
                for (pugi::xml_node inEdge : All(edges, "Edge[@nodeIn='" + Attr(node, "Id") + "' and @portIn='Destination']"))
                {
                    if (Attr(inEdge, "enabled") == "0") continue;
                    pugi::xml_node src = One(nodes, "Node[@Id='" + Attr(inEdge, "nodeOut") + "']");
                    const auto dest = byGuid.find(Lower(Attr(src, "EntityGUID_64")));
                    if (dest != byGuid.end() && Lower(Attr(dest->second, "Name")).find("close") != std::string::npos)
                        return true;
                }
                return false;
            }
            if (!Same(port.c_str(), "UnHide") || Attr(found->second, "HiddenInGame") != "1")
                return false;
            // An invisible wall, a force field or a solid the graph moves into place (Reckoning's
            // cabinet falling across the island's exit); not a damaged model swapped in (Reckoning).
            pugi::xml_node properties = found->second.child("Properties");
            const std::string model = Lower(Attr(found->second, "Geometry") + Attr(properties, "object_Model"));
            if (!In(Attr(found->second, "Material").c_str(), {"objects/nodraw", "objects/invisible_box"}) &&
                model.find("forcefield") == std::string::npos && !placed.count(found->first))
                return false;
            pugi::xml_node physics = properties.child("Physics");
            if (Same(targetClass.c_str(), "BasicEntity"))
                return Attr(physics, "bPhysicalize") == "1" && Attr(physics, "bRigidBody") != "1";
            return Same(targetClass.c_str(), "GeomEntity");
        };
        // A sequence that moves a platform (a static BasicEntity) lying under the trigger's box.
        auto rides = [&](pugi::xml_node trigger, pugi::xml_node sequence) {
            const auto found = moves.find(Lower(Attr(sequence.child("Inputs"), "seq_Sequence_File")));
            pugi::xml_node properties = trigger.child("Properties");
            float c[3], p[3];
            if (found == moves.end() || trigger.attribute("ParentId") ||
                std::sscanf(Attr(trigger, "Pos").c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) != 3)
                return false;
            const float half[3] = {properties.attribute("DimX").as_float() / 2, properties.attribute("DimY").as_float() / 2,
                properties.attribute("DimZ").as_float() / 2};
            for (const std::string& guid : found->second)
            {
                const auto platform = byGuid.find(guid);
                if (platform == byGuid.end() || platform->second.attribute("ParentId") ||
                    !Same(Attr(platform->second, "EntityClass").c_str(), "BasicEntity") ||
                    std::sscanf(Attr(platform->second, "Pos").c_str(), "%f,%f,%f", &p[0], &p[1], &p[2]) != 3)
                    continue;
                // A platform's pivot sits at its edge: within 3 m of the box, its floor at most 2 m below it.
                const float dx = std::max({c[0] - half[0] - p[0], 0.0f, p[0] - c[0] - half[0]});
                const float dy = std::max({c[1] - half[1] - p[1], 0.0f, p[1] - c[1] - half[1]});
                if (dx * dx + dy * dy <= 9 && p[2] >= c[2] - half[2] - 2 && p[2] <= c[2] + half[2])
                    return true;
            }
            return false;
        };
        std::unordered_set<std::string> gates;
        for (pugi::xml_node owner : All(objects, "Entity[FlowGraph]"))
            for (pugi::xml_node graph : All(owner, "FlowGraph"))
            {
                pugi::xml_node nodes = graph.child("Nodes");
                pugi::xml_node edges = graph.child("Edges");
                std::unordered_set<std::string> placed;
                for (pugi::xml_node move : All(nodes, "Node[@Class='Movement:MoveEntityTo' or @Class='Entity:BeamEntity']"))
                    placed.insert(Lower(Attr(move, "EntityGUID_64")));
                for (pugi::xml_node trigger : All(nodes, "Node[@Class='entity:ProximityTrigger' or @Class='entity:AreaTrigger']"))
                {
                    const std::string guid = Lower(trigger.attribute("GraphEntity") ? Attr(owner, "EntityGuid") : Attr(trigger, "EntityGUID_64"));
                    const auto triggerEntity = byGuid.find(guid);
                    std::vector<std::pair<std::string, std::string>> open = {{Attr(trigger, "Id"), "Enter"}};
                    std::unordered_set<std::string> seen = {Attr(trigger, "Id")};
                    bool shut = false;
                    while (!open.empty() && !shut)
                    {
                        const auto [id, port] = open.back();
                        open.pop_back();
                        for (pugi::xml_node edge : All(edges, "Edge[@nodeOut='" + id + "']"))
                        {
                            if (Attr(edge, "enabled") == "0" || (!port.empty() && Attr(edge, "portOut") != port))
                                continue;
                            pugi::xml_node target = One(nodes, "Node[@Id='" + Attr(edge, "nodeIn") + "']");
                            const std::string targetClass = Attr(target, "Class");
                            if (shuts(target, Attr(edge, "portIn"), nodes, edges, placed))
                                shut = true;
                            else if (Same(targetClass.c_str(), "Animations:PlaySequence") && In(Attr(edge, "portIn").c_str(), {"Trigger", "Stop"}))
                            {
                                // A stopped idle loop's Done starts the ride (the deck lift).
                                shut = triggerEntity != byGuid.end() && Same(Attr(triggerEntity->second, "EntityClass").c_str(), "ProximityTrigger") &&
                                    rides(triggerEntity->second, target);
                                if (seen.insert(Attr(target, "Id")).second)
                                    open.push_back({Attr(target, "Id"), "Done"});
                            }
                            else if (In(targetClass.c_str(), {"Logic:Any", "Logic:Once", "Time:Delay", "Logic:Blocker",
                                    "Movement:MoveEntityTo", "Vec3:FromVec3", "Math:Equal", "Entity:GetPos", "Entity:BeamEntity",
                                    "Mission:SetGameToken", "Mission:CheckGameToken", "Dialog:PlayDialog"}) &&
                                seen.insert(Attr(target, "Id")).second)
                                open.push_back({Attr(target, "Id"), ""});
                            else if (targetClass.compare(0, 7, "entity:") == 0 &&
                                !In(targetClass.c_str(), {"entity:ProximityTrigger", "entity:AreaTrigger"}))
                            {
                                // An entity node passes an event on through its output of the same name,
                                // and enabling a switch (Reckoning's SCRAM button) makes its Used reachable.
                                if (seen.insert(Attr(target, "Id") + ":" + Attr(edge, "portIn")).second)
                                    open.push_back({Attr(target, "Id"), Attr(edge, "portIn")});
                                if (Same(Attr(edge, "portIn").c_str(), "EnableUsable") && seen.insert(Attr(target, "Id") + ":Used").second)
                                    open.push_back({Attr(target, "Id"), "Used"});
                            }
                        }
                    }
                    if (shut) gates.insert(guid);
                }
            }
        for (const std::string& guid : gates)
        {
            const auto found = byGuid.find(guid);
            if (found == byGuid.end())
                continue;
            pugi::xml_node properties = Need(found->second, "Properties");
            if (Same(Attr(found->second, "EntityClass").c_str(), "AreaTrigger"))
            {
                Set(properties, "bCoopTeam", "1");
                continue;
            }
            if (!Same(Attr(found->second, "EntityClass").c_str(), "ProximityTrigger"))
                continue;
            const std::string selected = Attr(properties, "OnlySelectedEntity");
            if (Attr(properties, "bTriggerOnce") != "1" || Attr(properties, "bOnlyAI") == "1" ||
                Attr(properties, "bActivateWithUseButton") == "1" || !(selected.empty() || selected == "None"))
                continue;
            Set(properties, "bCoopTeam", "1");
        }
    }

    ZipReader& m_source;
    std::unordered_set<std::string> m_localTriggers;
};

// Levels -----------------------------------------------------------------------

std::wstring ResolveLocalizedPak(const std::wstring& game)
{
    const std::wstring pak = CoopLanguage::ResolveVoicePak(game);
    if (!pak.empty())
        return pak;
    throw Failure("No Crysis language archive (*.pak) found in: " + Utf8(game + L"\\Game\\Localized") +
        "\nCrysis 1.2.1 must be installed and the mod placed in the game's Mods folder.");
}

struct Paths
{
    std::wstring game;
    std::wstring mod;
    std::wstring exe;
    mutable std::wstring localizedPak;

    std::wstring Island() const { return game + L"\\Game\\Levels\\Island"; }
    std::wstring Village() const { return game + L"\\Game\\Levels\\Village"; }
    std::wstring Rescue() const { return game + L"\\Game\\Levels\\Rescue"; }
    std::wstring Harbor() const { return game + L"\\Game\\Levels\\Harbor"; }
    std::wstring Tank() const { return game + L"\\Game\\Levels\\Tank"; }
    std::wstring Mine() const { return game + L"\\Game\\Levels\\Mine"; }
    std::wstring Ice() const { return game + L"\\Game\\Levels\\Ice"; }
    std::wstring Ascension() const { return game + L"\\Game\\Levels\\Ascension"; }
    std::wstring Sphere() const { return game + L"\\Game\\Levels\\Sphere"; }
    std::wstring Fleet() const { return game + L"\\Game\\Levels\\Fleet"; }
    std::wstring Core() const { return game + L"\\Game\\Levels\\Core"; }
    std::wstring GameData() const { return game + L"\\Game\\GameData.pak"; }
    std::wstring ZPatch1() const { return game + L"\\Game\\ZPatch1.pak"; }
    const std::wstring& LocalizedPak() const
    {
        if (localizedPak.empty())
            localizedPak = ResolveLocalizedPak(game);
        return localizedPak;
    }
    std::wstring Level(const std::string& map) const { return mod + L"\\Game\\Levels\\" + Wide(map); }
    std::wstring Scripts() const { return mod + L"\\Game\\Scripts\\Entities\\Others"; }
    std::wstring ReinforcementScript() const { return mod + L"\\Game\\Scripts\\AI\\Behaviors\\Personalities\\Cover2\\Cover2CallReinforcements.lua"; }
    // The source level of a co-op level.
    std::wstring Source(const std::string& map) const { return map == "CoopFleet" ? Fleet() : map == "CoopAscension" ? Ascension() : map == "CoopSphere" ? Sphere() : map == "CoopIce" ? Ice() : map == "CoopCore" ? Core() : map == "CoopMine" ? Mine() : map == "CoopTank" ? Tank() : map == "CoopHarbor" ? Harbor() : map == "CoopRescue" ? Rescue() : map == "CoopVillage" ? Village() : Island(); }
};

// Every file the mod keeps under <mod>\Game outside Levels: the ones the
// package ships and the ones Generate writes. The server's file probe kicks a
// client whose loaded scripts differ from its own, so any other file there
// (an older version's, or a local experiment) breaks play with players who
// lack it. package.ps1 and install.ps1 check the shipped files against this.
const wchar_t* const ModFiles[] = {
    L"Libs\\UI\\FrontEnd\\MultiPlayer.gfx",
    L"Libs\\UI\\HUD_CoopDowned.gfx",
    L"Scripts\\AI\\Behaviors\\Personalities\\FollowerNPC\\FollowerNPCIdle.lua",
    L"Scripts\\Entities\\Triggers\\AreaTrigger.lua",
    L"Textures\\SplitScreen\\controller-xbox.dds",
    L"Textures\\SplitScreen\\controller-playstation.dds",
    L"Textures\\SplitScreen\\chat-preview.dds",
    L"Scripts\\AI\\Behaviors\\Personalities\\Cover2\\Cover2CallReinforcements.lua",
    L"Scripts\\Entities\\Others\\InteractiveEntity.lua",
    L"Scripts\\Entities\\Others\\Mine.lua",
    L"Scripts\\Entities\\Others\\Hazard.lua",
    L"Scripts\\Entities\\Doors\\AdvancedDoor.lua",
    L"Scripts\\Entities\\Items\\Item.lua",
    L"Scripts\\Entities\\Others\\Switch.lua",
    L"Scripts\\Entities\\Physics\\BasicEntity.lua",
    L"Scripts\\Entities\\Physics\\DestroyableObject.lua",
    L"Scripts\\Entities\\Physics\\PressurizedObject.lua",
    L"Scripts\\Entities\\Triggers\\CinematicTrigger.lua",
    L"Scripts\\Entities\\Triggers\\ProximityTrigger.lua",
    L"Scripts\\Utils\\EntityUtils.lua",
    L"Scripts\\Entities\\Items\\XML\\Weapons\\Multiplayer\\Vehicles\\APCCannon_AscMod.xml",
    L"Scripts\\Entities\\Items\\XML\\Weapons\\Multiplayer\\Vehicles\\SideWinder_AscMod.xml",
};

bool IsModFile(const std::wstring& relative)
{
    for (const wchar_t* file : ModFiles)
        if (_wcsicmp(file, relative.c_str()) == 0)
            return true;
    return false;
}

// Moves any other file out of <mod>\Game (Levels excepted) into <mod>\Removed,
// where the game does not read it.
void RemoveStrayFiles(const Paths& paths, const std::wstring& relative = L"")
{
    const std::wstring folder = paths.mod + L"\\Game" + (relative.empty() ? L"" : L"\\" + relative);
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileW((folder + L"\\*").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE)
        return;
    std::vector<std::pair<std::wstring, bool>> children;
    do
    {
        const std::wstring name = found.cFileName;
        if (name != L"." && name != L".." && !(found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            children.emplace_back(name, (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    } while (FindNextFileW(search, &found));
    FindClose(search);
    for (const auto& [name, directory] : children)
    {
        const std::wstring child = relative.empty() ? name : relative + L"\\" + name;
        if (directory)
        {
            if (!(relative.empty() && _wcsicmp(name.c_str(), L"Levels") == 0))
                RemoveStrayFiles(paths, child);
        }
        else if (!IsModFile(child))
        {
            const std::wstring target = paths.mod + L"\\Removed\\" + child;
            MakeDirs(target.substr(0, target.find_last_of(L'\\')));
            if (!MoveFileExW((folder + L"\\" + name).c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING))
                FileFailure("Fazla dosya kaldırılamadı", folder + L"\\" + name);
            Print("Mod klasöründe tanınmayan dosya Removed klasörüne taşındı: Game\\%s", Utf8(child).c_str());
        }
    }
}

// The test builds 166 to 169 did not know the controller pictures and moved them away: they come back.
void BringBackPictures(const Paths& paths)
{
    for (const wchar_t* file : {L"Textures\\SplitScreen\\controller-xbox.dds", L"Textures\\SplitScreen\\controller-playstation.dds"})
    {
        const std::wstring target = paths.mod + L"\\Game\\" + file, removed = paths.mod + L"\\Removed\\" + file;
        if (Exists(target) || !Exists(removed))
            continue;
        MakeDirs(target.substr(0, target.find_last_of(L'\\')));
        MoveFileExW(removed.c_str(), target.c_str(), 0);   // without them the page draws a controller of its own
    }
}

bool IsIntro(const std::string& map)
{
    return map == "CoopIntro";
}

bool IsWholeCampaign(const std::string& map)
{
    return map == "CoopVillage" || map == "CoopRescue" || map == "CoopHarbor" || map == "CoopTank" || map == "CoopMine" || map == "CoopCore" || map == "CoopIce" || map == "CoopSphere" || map == "CoopAscension" || map == "CoopFleet";
}

// Campaign levels run the source mission and need its scripts and dialogs.
bool IsCampaign(const std::string& map)
{
    return IsIntro(map) || IsWholeCampaign(map);
}

std::wstring SourceName(const std::string& map)
{
    return map == "CoopFleet" ? L"fleet" : map == "CoopAscension" ? L"ascension" : map == "CoopSphere" ? L"sphere" : map == "CoopIce" ? L"ice" : map == "CoopCore" ? L"core" : map == "CoopMine" ? L"mine" : map == "CoopTank" ? L"tank" : map == "CoopHarbor" ? L"harbor" : map == "CoopRescue" ? L"rescue" : IsWholeCampaign(map) ? L"village" : L"island";
}

// Changes when the generator or the player's game files change.
std::string Stamp(const Paths& paths, const std::string& map, const std::string& generator)
{
    const std::wstring folder = paths.Source(map);
    std::vector<std::wstring> sources = {folder + L"\\level.pak", folder + L"\\terraintexture.pak", folder + L"\\" + SourceName(map) + L".xml"};
    if (IsCampaign(map))
    {
        sources.push_back(paths.GameData());
        sources.push_back(paths.LocalizedPak());
        if (Exists(paths.ZPatch1()))
            sources.push_back(paths.ZPatch1());
    }
    std::string stamp = "generator " + generator + "\n";
    for (const std::wstring& source : sources)
    {
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (!GetFileAttributesExW(source.c_str(), GetFileExInfoStandard, &data))
            throw Failure("Missing game file: " + Utf8(source) + "\nCrysis 1.2.1 must be installed and the mod placed in the game's Mods folder.");
        const unsigned long long size = (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        const unsigned long long time = (static_cast<unsigned long long>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
        stamp += Utf8(source) + " " + std::to_string(size) + " " + std::to_string(time) + "\n";
    }
    return stamp;
}

std::vector<std::wstring> LevelFiles(const Paths& paths, const std::string& map)
{
    const std::wstring level = paths.Level(map);
    std::vector<std::wstring> files = {level + L"\\level.pak", level + L"\\terraintexture.pak", level + L"\\" + Wide(map) + L".xml",
        level + L"\\fixture.json"};
    if (IsIntro(map))
        for (const wchar_t* name : {L"intro.xml", L"flight.xml"})
            files.push_back(level + L"\\" + name);
    if (IsWholeCampaign(map))
        files.push_back(level + L"\\items.xml");
    if (map == "CoopAscension")
        for (const wchar_t* weapon : {L"APCCannon_AscMod", L"SideWinder_AscMod"})
            files.push_back(paths.mod + L"\\Game\\Scripts\\Entities\\Items\\XML\\Weapons\\Multiplayer\\Vehicles\\" + weapon + L".xml");
    if (IsCampaign(map))
    {
        files.push_back(level + L"\\dialogs.xml");
        files.push_back(paths.Scripts() + L"\\Switch.lua");
        files.push_back(paths.Scripts() + L"\\InteractiveEntity.lua");
        files.push_back(paths.ReinforcementScript());
        for (const wchar_t* script : {L"Entities\\Items\\Item.lua", L"Entities\\Others\\Mine.lua", L"Utils\\EntityUtils.lua", L"Entities\\Physics\\BasicEntity.lua",
                L"Entities\\Physics\\PressurizedObject.lua", L"Entities\\Physics\\DestroyableObject.lua", L"Entities\\Triggers\\CinematicTrigger.lua",
                L"Entities\\Triggers\\ProximityTrigger.lua", L"Entities\\Others\\Hazard.lua", L"Entities\\Doors\\AdvancedDoor.lua"})
            files.push_back(paths.mod + L"\\Game\\Scripts\\" + script);
    }
    return files;
}

bool UpToDate(const Paths& paths, const std::string& map, const std::string& stamp)
{
    for (const std::wstring& file : LevelFiles(paths, map))
        if (!Exists(file))
            return false;
    return ReadFile(paths.Level(map) + L"\\generator.stamp") == stamp;
}

DWORD CALLBACK CopyCancelCallback(
    LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER,
    DWORD, DWORD, HANDLE, HANDLE, LPVOID)
{
    return IsCancelled() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

void CopyInto(const std::wstring& from, const std::wstring& to)
{
    if (IsCancelled())
        throw Cancelled{};
    if (!CopyFileExW(from.c_str(), to.c_str(), CopyCancelCallback, nullptr, nullptr, 0))
    {
        if (GetLastError() == ERROR_REQUEST_ABORTED)
            throw Cancelled{};
        FileFailure("Dosya kopyalanamadı", to);
    }
}

// The level's map and loading screens come from its source level, as in the
// campaign; the rules and the name in the level list are the co-op ones.
void WriteMetaData(const Paths& paths, const std::string& map, const std::string& displayName, const std::wstring& staging)
{
    const std::wstring folder = paths.Source(map);
    pugi::xml_document original;
    Load(original, ReadFile(folder + L"\\" + SourceName(map) + L".xml"), Utf8(SourceName(map)) + ".xml");
    pugi::xml_document meta;
    pugi::xml_node root = meta.append_child("MetaData");
    for (const char* tag : {"MiniMap", "LoadingScreens", "HeaderText", "DescriptionText"})
        if (pugi::xml_node node = original.document_element().child(tag))
            root.append_copy(node);
    Set(root.append_child("Gamerules"), "MP1", "InstantAction");
    Set(root.append_child("Display"), "Name", displayName);
    std::vector<std::string> files;
    // Reckoning switches between several deck maps (Filename1..7).
    for (pugi::xml_attribute attribute : root.child("MiniMap").attributes())
        if (std::strncmp(attribute.name(), "Filename", 8) == 0 &&
            std::find(files.begin(), files.end(), std::string(attribute.as_string())) == files.end())
            files.push_back(attribute.as_string());
    for (pugi::xml_attribute screen : root.child("LoadingScreens").attributes())
        files.push_back(screen.as_string());
    for (const std::string& file : files)
        if (!file.empty() && file.find_first_of("/\\:") == std::string::npos)
            CopyInto(folder + L"\\" + Wide(file), staging + L"\\" + Wide(file));
    WriteFile(staging + L"\\" + Wide(map) + L".xml", Save(meta));
}

void Generate(const Paths& paths, const std::string& map, const std::string& stamp)
{
    EmitProgressStage(1, "parse");
    const std::wstring level = paths.Level(map);
    if (Exists(level) && !Exists(level + L"\\fixture.json"))
        throw Failure("Bu adda başka bir bölüm zaten var: " + Utf8(level));
    const std::wstring staging = level + L".partial";
    MakeDirs(paths.mod + L"\\Game\\Levels");
    if (Exists(staging))
        DeleteTree(staging);
    MakeDirs(staging);

    std::string fixture;
    IntroScripts scripts;
    if (IsWholeCampaign(map))
    {
        ZipReader source(paths.Source(map) + L"\\level.pak");
        ZipReader gameData(paths.GameData());
        ZipReader voices(paths.LocalizedPak());
        scripts = PatchScripts(gameData, paths.ZPatch1());
        CampaignBuilder builder(source, gameData, voices);
        builder.Build(staging, map);
        if (map == "CoopAscension")
        {
            // Campaign cannon heat, damage and missiles, read from this player's
            // install. Multiplayer otherwise replaces them with finite ammo.
            const std::wstring weapons = paths.mod + L"\\Game\\Scripts\\Entities\\Items\\XML\\Weapons\\Multiplayer\\Vehicles";
            MakeDirs(weapons);
            for (const char* name : {"APCCannon_AscMod", "SideWinder_AscMod"})
                WriteFile(weapons + L"\\" + Wide(name) + L".xml", gameData.Read((std::string("Scripts/Entities/Items/XML/Weapons/Vehicles/") + name + ".xml").c_str()));
        }
        WriteMetaData(paths, map, map, staging);
        fixture = "{\"FixtureVersion\":1,\"Map\":\"" + map + "\",\"Source\":\"" + Utf8(SourceName(map)) + "\"}";
    }
    else if (!IsIntro(map))
    {
        ZipReader island(paths.Island() + L"\\level.pak");
        Level base;
        const bool isIsland = map == "CoopIsland";
        BuildBase(island, isIsland, map, base);
        WriteLevelPak(island, staging + L"\\level.pak", LevelXml(base));
        WriteMetaData(paths, map, isIsland ? map : "Coop AI experiment", staging);
        fixture = "{\"FixtureVersion\":" + std::string(isIsland ? "2" : "3") + ",\"Map\":\"" + map + "\",\"EnemyCount\":3}";
    }
    else
    {
        ZipReader island(paths.Island() + L"\\level.pak");
        Level base;
        ZipReader gameData(paths.GameData());
        ZipReader voices(paths.LocalizedPak());
        scripts = PatchScripts(gameData, paths.ZPatch1());
        BuildBase(island, true, "CoopIsland", base);
        IntroBuilder builder(island, gameData, voices, base);
        const size_t presentation = builder.Build(staging);
        WriteMetaData(paths, map, "CoopIntro", staging);
        std::string names;
        for (const char* name : SequenceNames)
            names += std::string(names.empty() ? "" : ",") + "\"" + name + "\"";
        fixture = "{\"FixtureVersion\":1,\"Map\":\"CoopIntro\",\"EnemyCount\":3,\"PresentationEntityCount\":" + std::to_string(presentation) +
            ",\"IntroJoinSpawnSchema\":1,\"InitialSpawnCount\":4,\"SwitchHelperSchema\":1,\"InteractiveUseSchema\":1,\"SequenceNames\":[" + names +
            "],\"SequenceDurations\":[44,52,76,39.1,14],\"FreefallSchema\":1,\"LandingSchema\":1,\"FlowSchema\":1}";
    }
    EmitProgressStage(3, "terrain");
    CopyInto(paths.Source(map) + L"\\terraintexture.pak", staging + L"\\terraintexture.pak");
    // Reckoning's ship interiors are lit by lightmaps; its level.cfg sets the eye adaptation.
    for (const wchar_t* name : {L"levellm.pak", L"level.cfg"})
        if (IsWholeCampaign(map) && Exists(paths.Source(map) + L"\\" + name))
            CopyInto(paths.Source(map) + L"\\" + name, staging + L"\\" + name);
    WriteFile(staging + L"\\fixture.json", fixture + "\r\n");
    WriteFile(staging + L"\\generator.stamp", stamp);

    if (IsCancelled())
        throw Cancelled{};
    const std::wstring previous = level + L".previous";
    if (Exists(previous))
        DeleteTree(previous);
    if (Exists(level) && !MoveFileExW(level.c_str(), previous.c_str(), 0))
        FileFailure("Eski bölüm kaldırılamadı (oyun açık olabilir)", level);
    if (!MoveFileExW(staging.c_str(), level.c_str(), 0))
        FileFailure("Bölüm yerine konamadı", level);
    if (Exists(previous))
        DeleteTree(previous);
    for (const auto& entry : scripts.usableScripts)
    {
        std::wstring name = Wide(entry.first);
        std::replace(name.begin(), name.end(), L'/', L'\\');
        if (!IsModFile(name))
            throw Failure("ModFiles listesinde olmayan dosya üretiliyor: " + entry.first);
    }
    if (IsCampaign(map))
    {
        MakeDirs(paths.Scripts());
        WriteFile(paths.Scripts() + L"\\Switch.lua", scripts.switchScript);
        WriteFile(paths.Scripts() + L"\\InteractiveEntity.lua", scripts.interactiveScript);
        WriteFile(paths.Scripts() + L"\\Mine.lua", scripts.mineScript);
        MakeDirs(paths.mod + L"\\Game\\Scripts\\AI\\Behaviors\\Personalities\\Cover2");
        WriteFile(paths.ReinforcementScript(), scripts.reinforcementScript);
        for (const auto& [name, script] : scripts.usableScripts)
        {
            const std::wstring file = paths.mod + L"\\Game\\" + Wide(name);
            MakeDirs(file.substr(0, file.find_last_of(L"/\\")));
            WriteFile(file, script);
        }
    }
}

std::wstring Parent(const std::wstring& path)
{
    return path.substr(0, path.find_last_of(L'\\'));
}

std::wstring FullPath(const std::wstring& path)
{
    wchar_t buffer[4096];
    const DWORD length = GetFullPathNameW(path.c_str(), DWORD(std::size(buffer)), buffer, nullptr);
    std::wstring full(buffer, length);
    while (full.size() > 3 && (full.back() == L'\\' || full.back() == L'/'))
        full.pop_back();
    return full;
}

std::wstring CanonicalPathFromHandle(HANDLE handle)
{
    if (handle == INVALID_HANDLE_VALUE)
        return {};
    wchar_t buffer[4096];
    const DWORD len = GetFinalPathNameByHandleW(handle, buffer, DWORD(std::size(buffer)), FILE_NAME_NORMALIZED);
    if (len == 0 || len >= std::size(buffer))
        return {};
    std::wstring result(buffer, len);
    while (result.size() > 3 && (result.back() == L'\\' || result.back() == L'/'))
        result.pop_back();
    return result;
}

HANDLE OpenSafeStatusFile(const std::wstring& rawPath)
{
    if (rawPath.empty())
        return INVALID_HANDLE_VALUE;
    wchar_t tempBuf[MAX_PATH * 4];
    const DWORD tempLen = GetTempPathW(DWORD(std::size(tempBuf)), tempBuf);
    if (tempLen == 0 || tempLen >= std::size(tempBuf))
        return INVALID_HANDLE_VALUE;

    const HANDLE tempDir = CreateFileW(tempBuf, 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (tempDir == INVALID_HANDLE_VALUE)
        return INVALID_HANDLE_VALUE;
    const std::wstring canonicalTemp = CanonicalPathFromHandle(tempDir);
    CloseHandle(tempDir);
    if (canonicalTemp.empty())
        return INVALID_HANDLE_VALUE;

    const std::wstring full = FullPath(rawPath);
    const size_t sep = full.find_last_of(L'\\');
    if (sep == std::wstring::npos || sep == 0)
        return INVALID_HANDLE_VALUE;
    const std::wstring parent = full.substr(0, sep);

    const HANDLE parentDir = CreateFileW(parent.c_str(), 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (parentDir == INVALID_HANDLE_VALUE)
        return INVALID_HANDLE_VALUE;
    const std::wstring canonicalParent = CanonicalPathFromHandle(parentDir);
    CloseHandle(parentDir);

    const std::wstring tempPrefix = canonicalTemp + L"\\";
    const bool inTemp = (_wcsicmp(canonicalParent.c_str(), canonicalTemp.c_str()) == 0) ||
        (canonicalParent.size() > tempPrefix.size() &&
         _wcsnicmp(canonicalParent.c_str(), tempPrefix.c_str(), tempPrefix.size()) == 0);
    if (!inTemp)
        return INVALID_HANDLE_VALUE;

    const DWORD existingAttr = GetFileAttributesW(full.c_str());
    if (existingAttr != INVALID_FILE_ATTRIBUTES &&
        (existingAttr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return INVALID_HANDLE_VALUE;

    const HANDLE file = CreateFileW(full.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return INVALID_HANDLE_VALUE;

    BY_HANDLE_FILE_INFORMATION fi{};
    const std::wstring canonicalFile = CanonicalPathFromHandle(file);
    const bool safe = GetFileInformationByHandle(file, &fi) &&
        !(fi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
        canonicalFile.size() > tempPrefix.size() &&
        _wcsnicmp(canonicalFile.c_str(), tempPrefix.c_str(), tempPrefix.size()) == 0;
    if (!safe)
    {
        CloseHandle(file);
        return INVALID_HANDLE_VALUE;
    }
    return file;
}

std::wstring QuoteWindowsArg(const std::wstring& arg)
{
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t ch : arg)
    {
        if (ch == L'\\')
        {
            ++backslashes;
        }
        else if (ch == L'"')
        {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        }
        else
        {
            out.append(backslashes, L'\\');
            out.push_back(ch);
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

void ShowConsole()
{
    if (!g_console || GetConsoleWindow())
        return;
    if (AllocConsole())
    {
        FILE* stream = nullptr;
        freopen_s(&stream, "CONOUT$", "w", stdout);
        SetConsoleTitleW(L"Crysis Co-op");
    }
}

// Runs this program again as administrator and returns its exit code.
int RunElevated(int argc, wchar_t** argv)
{
    std::wstring parameters;
    for (int index = 1; index < argc; ++index)
        parameters += QuoteWindowsArg(argv[index]) + L" ";
    parameters += L"--elevated";
    wchar_t exe[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    SHELLEXECUTEINFOW info = {sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = exe;
    info.lpParameters = parameters.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info) || !info.hProcess)
        return 1;
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    return int(code);
}
}

int wmain(int argc, wchar_t** argv)
{
    SetConsoleOutputCP(CP_UTF8);
    Paths paths;
    std::vector<std::string> maps;
    bool automatic = false, force = false, elevated = false;
    std::wstring statusFilePath, cancelEventName;
    for (int index = 1; index < argc; ++index)
    {
        const std::wstring arg = argv[index];
        const bool hasValue = index + 1 < argc;
        if (arg == L"--game" && hasValue)
            paths.game = FullPath(argv[++index]);
        else if (arg == L"--mod" && hasValue)
            paths.mod = FullPath(argv[++index]);
        else if (arg == L"--map" && hasValue)
            maps.push_back(Utf8(argv[++index]));
        else if (arg == L"--auto")
            automatic = true;
        else if (arg == L"--quiet")
            g_console = false;
        else if (arg == L"--progress")
        {
            g_progress = true;
            g_console = false;
        }
        else if (arg == L"--status-file" && hasValue)
            statusFilePath = argv[++index];
        else if (arg == L"--cancel-event" && hasValue)
            cancelEventName = argv[++index];
        else if (arg == L"--force")
            force = true;
        else if (arg == L"--elevated")
            elevated = true;
        else if (arg == L"--list-mod-files")
        {
            for (const wchar_t* file : ModFiles)
                std::printf("%s\n", Utf8(file).c_str());
            return 0;
        }
        else
        {
            std::fprintf(stderr, "Kullanım: CrysisCoopLevels [--game <oyun>] [--mod <mod>] [--map CoopIntro|CoopVillage|CoopRescue|CoopHarbor|CoopTank|CoopMine|CoopCore|CoopIce|CoopSphere|CoopAscension|CoopFleet|CoopIsland|CoopAI] [--force]\n");
            return 2;
        }
    }
    if (!statusFilePath.empty())
        g_statusFile = OpenSafeStatusFile(statusFilePath);
    if (!cancelEventName.empty())
        g_cancelEvent = OpenEventW(SYNCHRONIZE, FALSE, cancelEventName.c_str());

    wchar_t exe[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    paths.exe = exe;
    // Installed as <game>\Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe.
    if (paths.mod.empty())
        paths.mod = Parent(Parent(paths.exe));
    if (paths.game.empty())
        paths.game = Parent(Parent(paths.mod));
    if (maps.empty())
    {
        maps.push_back("CoopIntro");
        maps.push_back("CoopVillage");
        maps.push_back("CoopRescue");
        maps.push_back("CoopHarbor");
        maps.push_back("CoopTank");
        maps.push_back("CoopMine");
        maps.push_back("CoopCore");
        maps.push_back("CoopIce");
        maps.push_back("CoopSphere");
        maps.push_back("CoopAscension");
        maps.push_back("CoopFleet");
    }
    for (const std::string& map : maps)
        if (map != "CoopIntro" && map != "CoopVillage" && map != "CoopRescue" && map != "CoopHarbor" && map != "CoopTank" && map != "CoopMine" && map != "CoopCore" && map != "CoopIce" && map != "CoopSphere" && map != "CoopAscension" && map != "CoopFleet" && map != "CoopIsland" && map != "CoopAI")
        {
            std::fprintf(stderr, "Bilinmeyen bölüm: %s\n", map.c_str());
            if (g_statusFile != INVALID_HANDLE_VALUE) CloseHandle(g_statusFile);
            if (g_cancelEvent) CloseHandle(g_cancelEvent);
            return 2;
        }

    // The client and its server may start together; one of them builds.
    const HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\CrysisCoopLevels");
    if (mutex)
        WaitForSingleObject(mutex, INFINITE);
    int result = 0;
    size_t builtCount = 0;
    try
    {
        if (IsCancelled())
            throw Cancelled{};
        RemoveStrayFiles(paths);
        BringBackPictures(paths);
        const std::string generator = Sha256(paths.exe);
        struct PendingMap
        {
            std::string name;
            size_t campaignIndex;
            std::string stamp;
        };
        std::vector<PendingMap> pending;
        std::vector<std::string> skipped;
        for (size_t i = 0; i < maps.size(); ++i)
        {
            if (IsCancelled())
                throw Cancelled{};
            const std::string& map = maps[i];
            const std::string stamp = Stamp(paths, map, generator);
            if (!force && UpToDate(paths, map, stamp))
            {
                if (!automatic && !g_progress)
                    Print("%s güncel.", map.c_str());
                skipped.push_back(map);
                continue;
            }
            pending.push_back({map, i + 1, stamp});
        }
        if (g_progress)
        {
            EmitProgress("PLAN " + std::to_string(pending.size()) + " " + std::to_string(maps.size()));
            if (!pending.empty())
            {
                for (const std::string& map : skipped)
                    EmitProgress("MAP_SKIP " + map);
            }
        }
        for (size_t idx = 0; idx < pending.size(); ++idx)
        {
            if (IsCancelled())
                throw Cancelled{};
            const PendingMap& item = pending[idx];
            g_progressCtx = {idx + 1, pending.size(), item.name};
            if (automatic)
                ShowConsole();
            Print("Crysis Co-op: %s bölümü oyunun kendi dosyalarından hazırlanıyor. Bu bir kez yapılır, lütfen bekle...", item.name.c_str());
            EmitProgress("MAP_START " + std::to_string(idx + 1) + " " + std::to_string(pending.size()) +
                " " + item.name + " " + std::to_string(item.campaignIndex) + " " + std::to_string(maps.size()));
            const DWORD started = GetTickCount();
            Generate(paths, item.name, item.stamp);
            ++builtCount;
            const double elapsed = (GetTickCount() - started) / 1000.0;
            Print("%s hazır (%.1f sn).", item.name.c_str(), elapsed);
            char elapsedBuf[32];
            std::snprintf(elapsedBuf, sizeof(elapsedBuf), "%.1f", elapsed);
            EmitProgress("MAP_DONE " + std::to_string(idx + 1) + " " + std::to_string(pending.size()) +
                " " + item.name + " " + elapsedBuf);
        }
        EmitProgress("DONE " + std::to_string(builtCount));
    }
    catch (const Cancelled&)
    {
        if (!g_progressCtx.map.empty())
        {
            const std::wstring staging = paths.Level(g_progressCtx.map) + L".partial";
            if (Exists(staging))
                DeleteTree(staging);
        }
        result = 5;
    }
    catch (const AccessDenied& error)
    {
        if (mutex)
            ReleaseMutex(mutex);
        if (g_progress)
        {
            if (!elevated)
            {
                EmitProgress("ELEVATE");
                result = 4;
            }
            else
            {
                EmitProgress("ERROR " + SanitizeLine(error.what()));
                result = 1;
            }
        }
        else if (!elevated && g_console)
        {
            Print("Oyun klasörüne yazmak için yönetici izni gerekiyor.");
            result = RunElevated(argc, argv);
        }
        else
        {
            Print("Hata: %s", error.what());
            result = 1;
        }
        if (mutex)
            CloseHandle(mutex);
        if (g_statusFile != INVALID_HANDLE_VALUE)
            CloseHandle(g_statusFile);
        if (g_cancelEvent)
            CloseHandle(g_cancelEvent);
        return result;
    }
    catch (const std::exception& error)
    {
        Print("Hata: %s", error.what());
        std::fprintf(stderr, "%s\n", error.what());
        EmitProgress("ERROR " + SanitizeLine(error.what()));
        if (automatic && g_console)
            MessageBoxW(nullptr, (L"Co-op bölümleri hazırlanamadı:\n\n" + Wide(error.what())).c_str(), L"Crysis Co-op", MB_OK | MB_ICONERROR);
        result = 1;
    }
    if (mutex)
    {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    if (g_statusFile != INVALID_HANDLE_VALUE)
        CloseHandle(g_statusFile);
    if (g_cancelEvent)
        CloseHandle(g_cancelEvent);
    return result == 0 && builtCount > 0 && automatic ? 3 : result;
}
