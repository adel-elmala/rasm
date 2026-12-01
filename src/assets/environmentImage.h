// clang-format off
#pragma once

#include "rasm/types.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace rasm
{
    bool                        decodeHdrEnvironment(const std::string& path, EnvironmentRaw& raw);
    bool                        readKtxEnvironmentSize(const std::string& path, uint32_t& width, uint32_t& height, std::string& error);
    bool                        decodeKtxEnvironment(const unsigned char* bytes, size_t size, EnvironmentRaw& raw, std::string& error);
}
// clang-format on
