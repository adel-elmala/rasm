// clang-format off
#pragma once

#include "game.h"

#include "rasm/rasm.h"

#include <cstdint>

// What moves around the fox and the lanterns: the smoke and the eyes of the shades, sparks and dust (particles), paw
// prints and the signs under the lanterns (decals).

constexpr uint32_t          PRINT_COUNT     = 160;                  // the newest prints; the oldest fade

struct ShadeLook
{
    rasm::ParticleEmitterHandle smoke;
    rasm::EntityHandle      eyes;
    rasm::MaterialHandle    eyeMaterial;
    bool                    smoking         = false;
    glm::vec3               middle          = glm::vec3(0.0f);      // of its smoke, in the last frame
};

struct LanternLook
{
    rasm::ParticleEmitterHandle sparks;
    rasm::DecalHandle       sign;
    float                   flame           = -1.0f;                // the one its sparks and sign show
};

struct Effects
{
    rasm::SceneHandle       scene;
    ShadeLook               shades[SHADE_COUNT];
    LanternLook             lanterns[LANTERN_COUNT];
    rasm::ParticleEmitterHandle dust;
    float                   sinceLanding    = 1.0f;                 // seconds
    bool                    inAir           = false;
    rasm::TextureHandle     printTexture;
    rasm::DecalHandle       prints[PRINT_COUNT];
    uint32_t                printCount      = 0;                    // made since the start
    rasm::EntityHandle      fox;
    int32_t                 paws[4]         = {};                   // the nodes of the fox's feet
};

// The paws leave prints where the clips walk and run put them down.
Effects                     createEffects(rasm::Engine& engine, rasm::SceneHandle scene, const Level& level, rasm::MeshHandle foxMesh, rasm::EntityHandle fox, uint32_t walk, uint32_t run);
// Once a frame, after the animation clock and the fox have moved. day: 0 to 1.
void                        updateEffects(rasm::Engine& engine, Effects& effects, const Game& game, float day, float seconds);
// clang-format on
