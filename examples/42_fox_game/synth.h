// clang-format off
#pragma once

#include <cstdint>
#include <vector>

// The game's sounds, computed: no sound files. Each is a row of samples between -1 and 1, one channel.
// tests/foxGameTests.cpp listens to them.

constexpr uint32_t          SAMPLE_RATE     = 48000;                // samples a second

enum class SoundId : uint32_t
{
    // These play once and end in silence.
    STEP,
    LAND,
    CHIME,                                                          // a lantern
    NOTICE,                                                         // a shade sees the fox
    CAUGHT,
    MORNING,
    // These repeat, and their end runs into their start.
    WIND,
    BIRDS,
    FLAME,
    STONE,                                                          // the gate moves
    SHADE_HUM,                                                      // the low part of a shade's voice, which walls let through
    SHADE_BREATH,                                                   // the high part, which they keep back
    COUNT,
};

constexpr uint32_t          SOUND_COUNT     = static_cast<uint32_t>(SoundId::COUNT);

bool                        isLoop(SoundId id);
std::vector<float>          makeSound(SoundId id);
// clang-format on
