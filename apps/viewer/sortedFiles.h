// clang-format off
#pragma once

#include <cstdint>
#include <string>

namespace viewer
{

    // The folder of the sorted copies (COPC files) of the scans the viewer opened, in the user's cache folder: the system or
    // the user can empty it at any time, and a scan is then sorted again.

    // Where the copy of this file is, or goes: another path once the file changes. Empty when there is no such file or folder.
    std::string             getSortedPath(const std::string& scan);
    // Marks a copy as used now.
    void                    touchSortedFile(const std::string& path);
    // Deletes the copies used longest ago until the others take less than the limit and the disk has room for this many
    // bytes, and what a stopped sort left.
    void                    trimSortedFiles(uint64_t room);

}
// clang-format on
