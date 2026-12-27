#include "sortedFiles.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <vector>

namespace viewer
{
    namespace
    {
        namespace fs = std::filesystem;

        struct SortedFile
        {
            fs::path path;
            fs::file_time_type used;
            uint64_t bytes = 0;
        };

        constexpr uint64_t MAX_BYTES = 20ull << 30;
        const char *const ENDING = ".copc.laz";
        constexpr size_t HASH_DIGITS = 16;
        // A sort that runs writes its files all the time: older ones are of a program that was stopped.
        constexpr std::chrono::hours ABANDONED(24);
    }

    namespace
    {
        fs::path fromUtf8(const std::string &text)
        {
            return {std::u8string(text.begin(), text.end())};
        }

        std::string toUtf8(const fs::path &path)
        {
            const std::u8string text = path.u8string();
            return {text.begin(), text.end()};
        }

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

        fs::path getFolder()
        {
#if defined(_WIN32)
            const fs::path base = getVariable("LOCALAPPDATA");
            const fs::path folder = "RASM Viewer/sorted";
#elif defined(__APPLE__)
            const fs::path base = getVariable("HOME");
            const fs::path folder = "Library/Caches/RASM Viewer/sorted";
#else
            const fs::path cache = getVariable("XDG_CACHE_HOME");
            const fs::path base = cache.empty() ? getVariable("HOME") : cache;
            const fs::path folder = cache.empty() ? ".cache/rasm-viewer/sorted" : "rasm-viewer/sorted";
#endif
            return base.empty() ? fs::path() : base / folder;
        }

        // What follows the hash and ENDING in the name of a file this program made: nothing for a copy, ".<number>.part" or
        // ".<number>.points" while it is written. False for any other file, which is not ours to delete.
        bool getRest(const std::string &name, std::string &rest)
        {
            const size_t end = HASH_DIGITS + std::strlen(ENDING);
            if (name.size() < end || name.find_first_not_of("0123456789abcdef") != HASH_DIGITS || name.compare(HASH_DIGITS, std::strlen(ENDING), ENDING) != 0)
                return false;
            rest = name.substr(end);
            if (rest.empty())
                return true;
            const size_t point = rest.find_first_not_of("0123456789", 1);
            return rest[0] == '.' && point != std::string::npos && point > 1 && (rest.substr(point) == ".part" || rest.substr(point) == ".points");
        }

        // FNV-1a.
        uint64_t hashText(const std::string &text)
        {
            uint64_t hash = 0xCBF29CE484222325ull;
            for (const char c : text)
                hash = (hash ^ static_cast<uint8_t>(c)) * 0x100000001B3ull;
            return hash;
        }

        bool isUsedBefore(const SortedFile &a, const SortedFile &b)
        {
            return a.used < b.used;
        }
    }

    std::string getSortedPath(const std::string &scan)
    {
        std::error_code error;
        const fs::path path = fs::canonical(fromUtf8(scan), error);
        const uint64_t size = error ? 0 : fs::file_size(path, error);
        const fs::file_time_type time = error ? fs::file_time_type() : fs::last_write_time(path, error);
        const fs::path folder = getFolder();
        if (error || folder.empty())
            return {};
        fs::create_directories(folder, error);
        if (error)
            return {};
        // The number is for what a sort writes: a new one leaves the older copies to trimSortedFiles.
        const std::string key = "2|" + toUtf8(path) + "|" + std::to_string(size) + "|" + std::to_string(static_cast<long long>(time.time_since_epoch().count()));
        char name[17] = {};
        std::snprintf(name, sizeof(name), "%016llx", static_cast<unsigned long long>(hashText(key)));
        return toUtf8(folder / (std::string(name) + ENDING));
    }

    void touchSortedFile(const std::string &path)
    {
        std::error_code ignored;
        fs::last_write_time(fromUtf8(path), fs::file_time_type::clock::now(), ignored);
    }

    void trimSortedFiles(uint64_t room)
    {
        std::vector<SortedFile> files;
        uint64_t bytes = 0;
        const fs::file_time_type now = fs::file_time_type::clock::now();
        std::error_code error;
        for (fs::directory_iterator it(getFolder(), error), end; !error && it != end; it.increment(error))
        {
            std::error_code gone;
            const SortedFile file = {.path = it->path(), .used = it->last_write_time(gone), .bytes = gone ? 0 : it->file_size(gone)};
            std::string rest;
            if (gone || !getRest(toUtf8(file.path.filename()), rest))
                continue;
            if (rest.empty())
            {
                files.push_back(file);
                bytes += file.bytes;
            }
            else if (now - file.used > ABANDONED)
                fs::remove(file.path, gone);
        }
        std::sort(files.begin(), files.end(), isUsedBefore);
        // The newest stays, however large it is.
        for (size_t f = 0; f + 1 < files.size(); ++f)
        {
            const fs::space_info space = fs::space(getFolder(), error);
            if (bytes <= MAX_BYTES && (error || space.available >= room))
                break;
            std::error_code open; // by another viewer, on Windows
            if (fs::remove(files[f].path, open))
                bytes -= files[f].bytes;
        }
    }
}
