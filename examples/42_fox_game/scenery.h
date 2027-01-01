// clang-format off
#pragma once

#include "level.h"

#include "rasm/rasm.h"

// What the level looks like: stone, grass, hills and lanterns, all made here in code.
struct Scenery
{
    rasm::EntityHandle      gate;
    rasm::EntityHandle      flames[LANTERN_COUNT];
    rasm::MaterialHandle    flameMaterials[LANTERN_COUNT];
    rasm::MaterialHandle    markMaterials[LANTERN_COUNT];           // over the gate, a mark for each lantern
    rasm::LightHandle       flameLights[LANTERN_COUNT];
};

Scenery                     createScenery(rasm::Engine& engine, rasm::SceneHandle scene, const Level& level);
// flame: 0 to 1. time makes it flicker.
void                        updateFlame(rasm::Engine& engine, const Scenery& scenery, const Level& level, uint32_t lantern, float flame, double time);
// clang-format on
