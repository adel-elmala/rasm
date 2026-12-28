#include "cacheFolder.h"

#include <cstdio>
#include <cstdlib>
#include <system_error>

namespace viewer
{
    namespace
    {
        namespace fs = std::filesystem;
    }

    namespace
    {
        // The variable's folder; empty when it names none, or one that depends on where the program was started.
        fs::path getVariable(const char *name)
        {
#if defined(_WIN32)
            const wchar_t *value = _wgetenv(fs::path(name).c_str());
#else
            const char *value = std::getenv(name);
#endif
            const fs::path path = value != nullptr ? fs::path(value) : fs::path();
            return path.is_absolute() ? path : fs::path();
        }
    }

    fs::path fromUtf8(const std::string &text)
    {
        return {std::u8string(text.begin(), text.end())};
    }

    std::string toUtf8(const fs::path &path)
    {
        const std::u8string text = path.u8string();
        return {text.begin(), text.end()};
    }

    fs::path getCacheFolder(const std::string &name)
    {
#if defined(_WIN32)
        const fs::path base = getVariable("LOCALAPPDATA");
        const fs::path folder = "RASM Viewer";
#elif defined(__APPLE__)
        const fs::path base = getVariable("HOME");
        const fs::path folder = "Library/Caches/RASM Viewer";
#else
        const fs::path cache = getVariable("XDG_CACHE_HOME");
        const fs::path base = cache.empty() ? getVariable("HOME") : cache;
        const fs::path folder = cache.empty() ? ".cache/rasm-viewer" : "rasm-viewer";
#endif
        if (base.empty())
            return {};
        const fs::path path = base / folder / name;
        std::error_code error;
        fs::create_directories(path, error);
        return error ? fs::path() : path;
    }

    fs::path getPicturesFolder()
    {
#if defined(_WIN32)
        const fs::path home = getVariable("USERPROFILE");
#else
        const fs::path home = getVariable("HOME");
#endif
        if (home.empty())
            return {};
        const fs::path path = home / "Pictures";
        std::error_code error;
        fs::create_directories(path, error);
        return error ? fs::path() : path;
    }

    std::string hashText(const std::string &text)
    {
        uint64_t hash = 0xCBF29CE484222325ull;
        for (const char c : text)
            hash = (hash ^ static_cast<uint8_t>(c)) * 0x100000001B3ull;
        char digits[17] = {};
        std::snprintf(digits, sizeof(digits), "%016llx", static_cast<unsigned long long>(hash));
        return digits;
    }
}
