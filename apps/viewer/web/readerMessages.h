// clang-format off
#pragma once

#include "scan.h"

#include <cstddef>
#include <vector>

namespace viewer
{

    // What the workers send to the page's program, as bytes. Both are built together, so a struct goes as it is in memory.

    // A scan without its file and its workers.
    std::vector<char>                       packScan(const Scan& scan);
    void                                    unpackScan(const std::vector<char>& bytes, Scan& scan);
    std::vector<char>                       packPoints(const NodePoints& points);
    void                                    unpackPoints(const std::vector<char>& bytes, NodePoints& points);

}
// clang-format on
