#pragma once

// Shared Crysis Game\Localized resolver for CrysisCoopLevels.
// Uses only Win32, miniz and standard C++ (no engine headers, no std::ifstream/istringstream).

#include <windows.h>
#include <miniz.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace CoopLanguage
{

struct LngDescriptor
{
    std::string language;
    std::string pak;
};

struct PakInspection
{
    bool valid = false;
    int voiceCount = 0;
    bool hasLocalizationXml = false;
    unsigned long long fileSize = 0;
};

enum class LaunchLanguageStatus
{
    UseNativeDefault,
    Override,
    Missing
};

struct LaunchLanguageResult
{
    LaunchLanguageStatus status = LaunchLanguageStatus::Missing;
    std::wstring language;
    std::wstring pakPath;
};

inline std::string Utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0)
        return {};
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

inline std::wstring Wide(const std::string& text)
{
    if (text.empty())
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    if (size <= 0)
        return {};
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), result.data(), size);
    return result;
}

inline std::string LowerAscii(std::string text)
{
    for (char& c : text)
    {
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    }
    return text;
}

inline std::string NormalizeZipPath(std::string text)
{
    for (char& c : text)
    {
        if (c == '\\')
            c = '/';
        else if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    }
    return text;
}

inline std::string Trim(std::string text)
{
    size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t' || text[start] == '\r' || text[start] == '\n'))
        ++start;
    size_t end = text.size();
    while (end > start && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' || text[end - 1] == '\n'))
        --end;
    return text.substr(start, end - start);
}

inline std::string StripLineComment(const std::string& line)
{
    bool inQuotes = false;
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i)
    {
        const char c = line[i];
        if (inQuotes)
        {
            if (c == quote)
                inQuotes = false;
            continue;
        }
        if (c == '"' || c == '\'')
        {
            inQuotes = true;
            quote = c;
            continue;
        }
        if (c == ';' || ((c == '-' || c == '/') && i + 1 < line.size() && line[i + 1] == c))
            return line.substr(0, i);
    }
    return line;
}

inline std::string StripQuotes(std::string text)
{
    text = Trim(std::move(text));
    if (text.size() >= 2 && ((text.front() == '"' && text.back() == '"') || (text.front() == '\'' && text.back() == '\'')))
        text = text.substr(1, text.size() - 2);
    return Trim(std::move(text));
}

inline bool IsSafeFileName(const std::string& name)
{
    if (name.empty() || name == "." || name == ".." || name.find("..") != std::string::npos)
        return false;
    for (unsigned char c : name)
    {
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|')
            return false;
    }
    return true;
}

inline std::string ReadSmallTextFile(const std::wstring& path)
{
    const HANDLE file = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 1024 * 1024)
    {
        CloseHandle(file);
        return {};
    }
    std::string raw(size_t(size.QuadPart), '\0');
    size_t totalRead = 0;
    while (totalRead < raw.size())
    {
        DWORD chunk = 0;
        if (!ReadFile(file, raw.data() + totalRead, DWORD(raw.size() - totalRead), &chunk, nullptr) || chunk == 0)
            break;
        totalRead += chunk;
    }
    CloseHandle(file);
    raw.resize(totalRead);

    // Strip UTF-8 BOM.
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xef &&
        static_cast<unsigned char>(raw[1]) == 0xbb &&
        static_cast<unsigned char>(raw[2]) == 0xbf)
    {
        raw.erase(0, 3);
        return raw;
    }

    // Decode UTF-16LE / UTF-16BE BOM into UTF-8.
    if (raw.size() >= 2)
    {
        const unsigned char b0 = static_cast<unsigned char>(raw[0]);
        const unsigned char b1 = static_cast<unsigned char>(raw[1]);
        if ((b0 == 0xff && b1 == 0xfe) || (b0 == 0xfe && b1 == 0xff))
        {
            const bool bigEndian = (b0 == 0xfe);
            const size_t wcharCount = (raw.size() - 2) / 2;
            std::wstring wide(wcharCount, L'\0');
            for (size_t i = 0; i < wcharCount; ++i)
            {
                const unsigned char lo = static_cast<unsigned char>(raw[2 + i * 2]);
                const unsigned char hi = static_cast<unsigned char>(raw[2 + i * 2 + 1]);
                wide[i] = bigEndian ? wchar_t((lo << 8) | hi) : wchar_t((hi << 8) | lo);
            }
            return Utf8(wide);
        }
    }

    return raw;
}

inline std::vector<std::string> SplitLines(const std::string& text)
{
    std::vector<std::string> lines;
    size_t start = 0;
    for (size_t end; (end = text.find('\n', start)) != std::string::npos; start = end + 1)
        lines.push_back(text.substr(start, end - start));
    lines.push_back(text.substr(start));
    return lines;
}

inline LngDescriptor ParseLngFile(const std::wstring& lngPath)
{
    LngDescriptor desc;
    const std::string content = ReadSmallTextFile(lngPath);
    if (content.empty())
        return desc;
    for (const std::string& rawLine : SplitLines(content))
    {
        const std::string line = Trim(StripLineComment(rawLine));
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = LowerAscii(Trim(line.substr(0, eq)));
        const std::string value = StripQuotes(line.substr(eq + 1));
        if (key == "pak" && IsSafeFileName(value))
            desc.pak = value;
        else if (key == "language" && IsSafeFileName(value))
            desc.language = value;
    }
    return desc;
}

inline std::string ParseConfiguredLanguage(const std::wstring& gameRoot)
{
    std::string language;
    for (const std::wstring& cfgPath : {gameRoot + L"\\Game\\system.cfg", gameRoot + L"\\system.cfg"})
    {
        const std::string content = ReadSmallTextFile(cfgPath);
        if (content.empty())
            continue;
        for (const std::string& rawLine : SplitLines(content))
        {
            const std::string line = Trim(StripLineComment(rawLine));
            if (line.size() <= 10 || _strnicmp(line.c_str(), "g_language", 10) != 0)
                continue;
            const char sep = line[10];
            if (sep != ' ' && sep != '\t' && sep != '=')
                continue;
            size_t pos = 10;
            while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t'))
                ++pos;
            if (pos < line.size() && line[pos] == '=')
                ++pos;
            const std::string value = StripQuotes(line.substr(pos));
            if (IsSafeFileName(value))
                language = value;
        }
    }
    return language;
}

inline std::string CanonicalLanguageName(const std::string& raw)
{
    static const char* const Known[] = {
        "English", "Turkish", "German", "French", "Italian", "Spanish",
        "Russian", "Polish", "Czech", "Hungarian", "Japanese", "Chinese", "Thai"
    };
    for (const char* name : Known)
    {
        if (_stricmp(raw.c_str(), name) == 0)
            return name;
    }
    return raw;
}

inline std::string DetectSystemLanguage()
{
    auto mapPrimary = [](WORD primary) -> const char* {
        switch (primary)
        {
        case LANG_ENGLISH:    return "English";
        case LANG_GERMAN:     return "German";
        case LANG_CZECH:
        case LANG_SLOVAK:     return "Czech";
        case LANG_POLISH:     return "Polish";
        case LANG_SPANISH:    return "Spanish";
        case LANG_FRENCH:     return "French";
        case LANG_ITALIAN:    return "Italian";
        case LANG_HUNGARIAN:  return "Hungarian";
        case LANG_RUSSIAN:
        case LANG_BELARUSIAN: return "Russian";
        case LANG_TURKISH:    return "Turkish";
        case LANG_JAPANESE:   return "Japanese";
        case LANG_CHINESE:    return "Chinese";
        case LANG_THAI:       return "Thai";
        default:              return nullptr;
        }
    };
    if (const char* ui = mapPrimary(PRIMARYLANGID(GetUserDefaultUILanguage())))
        return ui;
    if (const char* def = mapPrimary(PRIMARYLANGID(GetUserDefaultLangID())))
        return def;
    return {};
}

inline std::string StripPakExtension(const std::string& fileName)
{
    if (fileName.size() > 4 && _stricmp(fileName.c_str() + fileName.size() - 4, ".pak") == 0)
        return fileName.substr(0, fileName.size() - 4);
    return fileName;
}

// Crysis patch archives are named <Language>1.pak .. <Language>5.pak.
inline bool IsPatchPakStem(const std::string& stem)
{
    return stem.size() >= 2 && stem.back() >= '1' && stem.back() <= '5';
}

inline std::wstring CanonicalChildPath(const std::wstring& dir, const std::wstring& name)
{
    if (name.empty())
        return {};
    WIN32_FIND_DATAW found{};
    const HANDLE search = FindFirstFileW((dir + L"\\" + name).c_str(), &found);
    if (search == INVALID_HANDLE_VALUE)
        return {};
    FindClose(search);
    if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        return {};
    return dir + L"\\" + found.cFileName;
}

inline PakInspection InspectPak(const std::wstring& path, int voiceStopAt = 100)
{
    PakInspection info;
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attr) ||
        (attr.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return info;
    info.fileSize = (static_cast<unsigned long long>(attr.nFileSizeHigh) << 32) | attr.nFileSizeLow;
    if (info.fileSize == 0)
        return info;

    mz_zip_archive zip{};
    if (!mz_zip_reader_init_file(&zip, Utf8(path).c_str(), 0))
        return info;

    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    info.valid = (count > 0);
    const std::string dialogPrefix = "languages/dialog/";
    const std::string langPrefix = "languages/";

    for (mz_uint index = 0; index < count; ++index)
    {
        char name[1024] = {};
        mz_zip_reader_get_filename(&zip, index, name, sizeof(name));
        const std::string norm = NormalizeZipPath(name);
        if (norm.size() > dialogPrefix.size() + 4 &&
            norm.compare(0, dialogPrefix.size(), dialogPrefix) == 0 &&
            norm.compare(norm.size() - 4, 4, ".mp2") == 0)
        {
            ++info.voiceCount;
        }
        else if (!info.hasLocalizationXml &&
            norm.size() > langPrefix.size() + 4 &&
            norm.compare(0, langPrefix.size(), langPrefix) == 0 &&
            norm.compare(norm.size() - 4, 4, ".xml") == 0)
        {
            info.hasLocalizationXml = true;
        }
        if (voiceStopAt > 0 && info.voiceCount >= voiceStopAt && info.hasLocalizationXml)
            break;
    }

    mz_zip_reader_end(&zip);
    return info;
}

// Finds the best installed localized voice archive in Game\Localized without assuming English.pak exists.
// Prefers the player's active language archive (system.cfg / Default.lng / Windows locale) if it has
// dialog voices, then English.pak, any other *.lng, or the largest valid base *.pak.
inline std::wstring ResolveVoicePak(const std::wstring& gameRoot)
{
    const std::wstring dir = gameRoot + L"\\Game\\Localized";
    std::wstring bestPartialPak;
    int bestPartialVoices = 0;
    std::wstring bestXmlPak;
    unsigned long long bestXmlSize = 0;
    std::wstring fallbackValidPak;
    unsigned long long fallbackValidSize = 0;
    std::unordered_set<std::wstring> tried;

    auto tryCandidate = [&](const std::wstring& name) -> std::wstring {
        if (name.empty())
            return {};
        const std::wstring full = CanonicalChildPath(dir, name);
        if (full.empty())
            return {};
        std::wstring key = full;
        for (wchar_t& ch : key)
            ch = std::towlower(ch);
        if (!tried.insert(key).second)
            return {};

        const PakInspection info = InspectPak(full, 100);
        if (!info.valid)
            return {};
        if (info.voiceCount >= 100)
            return full;
        if (info.voiceCount > bestPartialVoices)
        {
            bestPartialVoices = info.voiceCount;
            bestPartialPak = full;
        }
        if (info.hasLocalizationXml && info.fileSize > bestXmlSize)
        {
            bestXmlSize = info.fileSize;
            bestXmlPak = full;
        }
        if (info.fileSize > fallbackValidSize)
        {
            fallbackValidSize = info.fileSize;
            fallbackValidPak = full;
        }
        return {};
    };

    auto tryLngDescriptor = [&](const LngDescriptor& desc) -> std::wstring {
        if (!desc.pak.empty())
        {
            if (const std::wstring fromPak = tryCandidate(Wide(desc.pak)); !fromPak.empty())
                return fromPak;
        }
        if (!desc.language.empty())
        {
            if (const std::wstring fromLang = tryCandidate(Wide(desc.language + ".pak")); !fromLang.empty())
                return fromLang;
        }
        return {};
    };

    // 1. Explicit g_language in system.cfg.
    if (const std::string cfgLang = ParseConfiguredLanguage(gameRoot); !cfgLang.empty())
    {
        const std::wstring wideLang = Wide(cfgLang);
        if (const std::wstring fromLng = tryLngDescriptor(ParseLngFile(dir + L"\\" + wideLang + L".lng")); !fromLng.empty())
            return fromLng;
        if (const std::wstring direct = tryCandidate(wideLang + L".pak"); !direct.empty())
            return direct;
    }

    // 2. Default language descriptor (Game\Localized\Default.lng).
    if (const std::wstring fromDefault = tryLngDescriptor(ParseLngFile(dir + L"\\Default.lng")); !fromDefault.empty())
        return fromDefault;

    // 3. Windows UI language (when Default.lng is missing or points to a missing pak).
    if (const std::string sysLang = DetectSystemLanguage(); !sysLang.empty())
    {
        const std::wstring wideLang = Wide(sysLang);
        if (const std::wstring fromLng = tryLngDescriptor(ParseLngFile(dir + L"\\" + wideLang + L".lng")); !fromLng.empty())
            return fromLng;
        if (const std::wstring direct = tryCandidate(wideLang + L".pak"); !direct.empty())
            return direct;
    }

    // 4. English.pak (covers subtitle-only localizations layered over English voices).
    if (const std::wstring english = tryCandidate(L"English.pak"); !english.empty())
        return english;

    // 5. Any other *.lng descriptor in Game\Localized\.
    {
        std::vector<std::wstring> lngFiles;
        WIN32_FIND_DATAW found{};
        const HANDLE search = FindFirstFileW((dir + L"\\*.lng").c_str(), &found);
        if (search != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                    lngFiles.emplace_back(found.cFileName);
            } while (FindNextFileW(search, &found));
            FindClose(search);
        }
        std::sort(lngFiles.begin(), lngFiles.end());
        for (const std::wstring& lng : lngFiles)
        {
            if (const std::wstring pak = tryLngDescriptor(ParseLngFile(dir + L"\\" + lng)); !pak.empty())
                return pak;
        }
    }

    // 6. Any *.pak in Game\Localized\, base archives before patch archives, largest first.
    {
        struct PakEntry
        {
            std::wstring name;
            bool isPatch;
            unsigned long long size;
        };
        std::vector<PakEntry> paks;
        WIN32_FIND_DATAW found{};
        const HANDLE search = FindFirstFileW((dir + L"\\*.pak").c_str(), &found);
        if (search != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                {
                    const std::wstring wname = found.cFileName;
                    const unsigned long long size = (static_cast<unsigned long long>(found.nFileSizeHigh) << 32) | found.nFileSizeLow;
                    const std::string stem = StripPakExtension(Utf8(wname));
                    paks.push_back({wname, IsPatchPakStem(stem), size});
                }
            } while (FindNextFileW(search, &found));
            FindClose(search);
        }
        std::sort(paks.begin(), paks.end(), [](const PakEntry& a, const PakEntry& b) {
            if (a.isPatch != b.isPatch)
                return !a.isPatch;
            return a.size != b.size ? a.size > b.size : _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
        });
        for (const PakEntry& pak : paks)
        {
            if (const std::wstring resolved = tryCandidate(pak.name); !resolved.empty())
                return resolved;
        }
    }

    if (!bestPartialPak.empty())
        return bestPartialPak;
    if (!bestXmlPak.empty())
        return bestXmlPak;
    return fallbackValidPak;
}

// Determines whether C1-Launcher / CrySystem can boot with the existing Default.lng/system.cfg,
// or whether -language <lang> is needed so the game does not abort looking for English.pak.
inline LaunchLanguageResult ResolveLaunchLanguage(const std::wstring& gameRoot)
{
    const std::wstring dir = gameRoot + L"\\Game\\Localized";

    // Helper: validates that Game\Localized\<lang>.pak exists and is a readable ZIP archive.
    auto checkNativeLang = [&](const std::string& lang, LaunchLanguageResult& out) -> bool {
        if (!IsSafeFileName(lang))
            return false;
        const std::wstring full = CanonicalChildPath(dir, Wide(lang + ".pak"));
        if (full.empty())
            return false;
        const PakInspection info = InspectPak(full, 1);
        if (!info.valid)
            return false;
        out.status = LaunchLanguageStatus::UseNativeDefault;
        out.language = Wide(CanonicalLanguageName(lang));
        out.pakPath = full;
        return true;
    };

    // 1. Check what C1-Launcher's LanguageHook will actually select without -language.
    // If system.cfg sets g_language, LanguageHook returns it verbatim without checking file existence.
    const std::string cfgLang = ParseConfiguredLanguage(gameRoot);
    const LngDescriptor def = ParseLngFile(dir + L"\\Default.lng");

    if (!cfgLang.empty())
    {
        LaunchLanguageResult nativeRes;
        if (checkNativeLang(cfgLang, nativeRes))
            return nativeRes;
        // system.cfg points to a missing or corrupt language pak; fall through and override it.
    }
    else if (!def.language.empty())
    {
        LaunchLanguageResult nativeRes;
        if (checkNativeLang(def.language, nativeRes))
            return nativeRes;
        // Default.lng points to a missing or corrupt language pak (commonly English.pak); override it.
    }

    // 2. Native startup would fail (missing/broken Default.lng, missing English.pak, or broken system.cfg).
    // Select the best actually-installed base language whose Game\Localized\<lang>.pak is a valid archive.
    struct BestCandidate
    {
        int tier = -1;
        int voices = 0;
        unsigned long long size = 0;
        std::wstring language;
        std::wstring pakPath;
    } best;

    std::unordered_set<std::wstring> tried;
    auto tryCandidateLang = [&](const std::string& rawLang) -> bool {
        const std::string clean = StripPakExtension(rawLang);
        if (!IsSafeFileName(clean))
            return false;
        const std::string canonical = CanonicalLanguageName(clean);
        const std::wstring full = CanonicalChildPath(dir, Wide(canonical + ".pak"));
        if (full.empty())
            return false;

        std::wstring key = full;
        for (wchar_t& ch : key)
            ch = std::towlower(ch);
        if (!tried.insert(key).second)
            return false;

        const PakInspection info = InspectPak(full, 100);
        if (!info.valid)
            return false;

        const bool isPatch = IsPatchPakStem(canonical);
        int tier = 0;
        if (!isPatch && info.voiceCount >= 100)
            tier = 3;
        else if (!isPatch && (info.voiceCount > 0 || info.hasLocalizationXml))
            tier = 2;
        else if (!isPatch)
            tier = 1;
        else
            tier = 0;

        if (tier > best.tier ||
            (tier == best.tier && info.voiceCount > best.voices) ||
            (tier == best.tier && info.voiceCount == best.voices && info.fileSize > best.size))
        {
            best.tier = tier;
            best.voices = info.voiceCount;
            best.size = info.fileSize;
            best.language = Wide(canonical);
            best.pakPath = full;
        }
        return tier == 3;
    };

    // 2a. If Default.lng's PAK field points to a valid pak under a different stem (e.g. Turkish.pak).
    if (!def.pak.empty() && tryCandidateLang(def.pak))
        return {LaunchLanguageStatus::Override, best.language, best.pakPath};

    // 2b. Windows UI language.
    if (const std::string sysLang = DetectSystemLanguage(); !sysLang.empty())
    {
        if (tryCandidateLang(sysLang))
            return {LaunchLanguageStatus::Override, best.language, best.pakPath};
    }

    // 2c. English (only if English.pak is actually present and valid).
    if (tryCandidateLang("English"))
        return {LaunchLanguageStatus::Override, best.language, best.pakPath};

    // 2d. Any other *.lng descriptor in Game\Localized\.
    {
        std::vector<std::wstring> lngFiles;
        WIN32_FIND_DATAW found{};
        const HANDLE search = FindFirstFileW((dir + L"\\*.lng").c_str(), &found);
        if (search != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                    lngFiles.emplace_back(found.cFileName);
            } while (FindNextFileW(search, &found));
            FindClose(search);
        }
        std::sort(lngFiles.begin(), lngFiles.end());
        for (const std::wstring& lng : lngFiles)
        {
            if (_wcsicmp(lng.c_str(), L"Default.lng") == 0)
                continue;
            const LngDescriptor desc = ParseLngFile(dir + L"\\" + lng);
            if (!desc.language.empty() && tryCandidateLang(desc.language))
                return {LaunchLanguageStatus::Override, best.language, best.pakPath};
            if (!desc.pak.empty() && tryCandidateLang(desc.pak))
                return {LaunchLanguageStatus::Override, best.language, best.pakPath};
        }
    }

    // 2e. Any *.pak in Game\Localized\, base archives before patch archives, largest first.
    {
        struct PakEntry
        {
            std::string stem;
            bool isPatch;
            unsigned long long size;
        };
        std::vector<PakEntry> paks;
        WIN32_FIND_DATAW found{};
        const HANDLE search = FindFirstFileW((dir + L"\\*.pak").c_str(), &found);
        if (search != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                {
                    const std::string stem = StripPakExtension(Utf8(found.cFileName));
                    const unsigned long long size = (static_cast<unsigned long long>(found.nFileSizeHigh) << 32) | found.nFileSizeLow;
                    paks.push_back({stem, IsPatchPakStem(stem), size});
                }
            } while (FindNextFileW(search, &found));
            FindClose(search);
        }
        std::sort(paks.begin(), paks.end(), [](const PakEntry& a, const PakEntry& b) {
            if (a.isPatch != b.isPatch)
                return !a.isPatch;
            return a.size != b.size ? a.size > b.size : _stricmp(a.stem.c_str(), b.stem.c_str()) < 0;
        });
        for (const PakEntry& pak : paks)
        {
            if (tryCandidateLang(pak.stem))
                return {LaunchLanguageStatus::Override, best.language, best.pakPath};
        }
    }

    if (best.tier >= 0)
        return {LaunchLanguageStatus::Override, best.language, best.pakPath};

    return {};
}

} // namespace CoopLanguage
