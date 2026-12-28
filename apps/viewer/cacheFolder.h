// clang-format off
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace viewer
{

    // The user's folders. The viewer's part of the cache folder can be emptied by the system or the user at any time.

    std::filesystem::path                   fromUtf8(const std::string& text);
    std::string                             toUtf8(const std::filesystem::path& path);
    // A folder in it, made when it is not there. Empty when there is none.
    std::filesystem::path                   getCacheFolder(const std::string& name);
    // The user's pictures, made when it is not there. Empty when there is none.
    std::filesystem::path                   getPicturesFolder();
    // 16 hexadecimal digits, for a file's name: FNV-1a.
    std::string                             hashText(const std::string& text);

}
// clang-format on
