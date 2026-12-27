#include "sortedFiles.h"
#include "cacheFolder.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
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
        const char *const FOLDER = "sorted";
        const char *const ENDING = ".copc.laz";
        constexpr size_t HASH_DIGITS = 16;
        // A sort that runs writes its files all the time: older ones are of a program that was stopped.
        constexpr std::chrono::hours ABANDONED(24);
    }

    namespace
    {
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
        const fs::path folder = error ? fs::path() : getCacheFolder(FOLDER);
        if (error || folder.empty())
            return {};
        // The number is for what a sort writes: a new one leaves the older copies to trimSortedFiles.
        const std::string key = "3|" + toUtf8(path) + "|" + std::to_string(size) + "|" + std::to_string(static_cast<long long>(time.time_since_epoch().count()));
        return toUtf8(folder / (hashText(key) + ENDING));
    }

    void touchSortedFile(const std::string &path)
    {
        std::error_code ignored;
        fs::last_write_time(fromUtf8(path), fs::file_time_type::clock::now(), ignored);
    }

    void trimSortedFiles(uint64_t room)
    {
        const fs::path folder = getCacheFolder(FOLDER);
        std::vector<SortedFile> files;
        uint64_t bytes = 0;
        const fs::file_time_type now = fs::file_time_type::clock::now();
        std::error_code error;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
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
            const fs::space_info space = fs::space(folder, error);
            if (bytes <= MAX_BYTES && (error || space.available >= room))
                break;
            std::error_code open; // by another viewer, on Windows
            if (fs::remove(files[f].path, open))
                bytes -= files[f].bytes;
        }
    }
}
