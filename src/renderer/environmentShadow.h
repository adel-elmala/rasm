// clang-format off
#pragma once

#include "rasm/types.h"

#include "glm/glm.hpp"

#include <cstdint>
#include <vector>

namespace rasm
{

    // Must match shaders/lib/environmentShadow.slang and shaders/passes/environmentShadow.slang.
    constexpr uint32_t  ENVIRONMENT_GRID_CELLS  = 64;       // on each axis
    constexpr uint32_t  ENVIRONMENT_DIRECTIONS  = 64;       // one a frame

    // The shadows in the environment's light around one camera in one scene (src/renderer/environmentShadow.cpp). The cells
    // belong to the world: they stay where they are while the camera moves, and new ones come in at the grid's border.
    struct EnvironmentShadowGrid
    {
        SceneHandle     scene;
        CameraHandle    camera;                             // invalid: a free slot
        BufferHandle    answers;                            // per cell: which directions are open, and which were asked
        BufferHandle    cells;                              // per cell: its openness, what the surfaces' shaders read
        BufferHandle    data[MAX_FRAMES_IN_FLIGHT];         // gfx::EnvironmentGrid, then the directions
        std::vector<RenderTargetHandle> maps;               // the scene's depth from one direction, one per view of the camera in a graph. Kept, so a graph that is built again has the same scene views
        glm::ivec3      firstCell                           = glm::ivec3(0);    // the world cell at the grid's corner, in the last frame that filled it
        float           cellSize                            = 0.0f;             // 0: nothing is filled yet
        uint32_t        direction                           = 0;                // the next frame's
        uint32_t        filledSync                          = UINT32_MAX;       // GpuScene::syncCount of the last frame that filled it
    };

    struct EnvironmentShadowGrids
    {
        std::vector<EnvironmentShadowGrid>  grids;
        PipelineHandle                      pipeline;
    };

    // Direction i of ENVIRONMENT_DIRECTIONS, spread evenly over the sphere. Any few in a row are spread as well, so a cell
    // that was asked only those has a fair first guess.
    glm::vec3           getEnvironmentDirection(uint32_t i);

}
// clang-format on
