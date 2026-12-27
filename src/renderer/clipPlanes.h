// clang-format off
#pragma once

#include "rasm/clipPlanes.h"
#include "renderer/uberMaterialTypes.h"

namespace rasm
{

    bool                checkClipPlanes(const ClipPlanes& clip);
    // Into sceneData's clipPlanes and clipPlaneCount, in the render space of origin.
    void                writeClipPlanes(const ClipPlanes& clip, const glm::dvec3& origin, gfx::SceneData& sceneData);

}
// clang-format on
