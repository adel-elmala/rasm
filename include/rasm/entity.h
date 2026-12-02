// clang-format off
#pragma once

#include "rasm/decal.h"
#include "rasm/types.h"
#include "rasm/transform.h"

#include <string>

namespace rasm
{

    constexpr uint32_t MAX_ENTITIES = 1u << 18;

    // an entity represent a model in the scene, containing references to its mesh and material.
    struct Entity
    {
        EntityHandle handle{};
        std::string name;
        MeshHandle mesh{};
        MaterialHandle material{};
        Transform transform{};
        DecalReceive receivesDecals = DecalReceive::AUTO;
    };

}
// clang-format on