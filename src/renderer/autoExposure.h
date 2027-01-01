// clang-format off
#pragma once

#include "rasm/camera.h"
#include "rasm/handle.h"
#include "rasm/types.h"

#include <cstdint>
#include <vector>

namespace rasm
{

    // The Exposure pass splits the image into this many tiles and writes the mean log2 luminance of each
    // (shaders/passes/autoExposure.slang).
    constexpr uint32_t  METER_COLUMNS       = 64;
    constexpr uint32_t  METER_ROWS          = 36;
    constexpr uint32_t  METER_TILES         = METER_COLUMNS * METER_ROWS;
    // The mean is found without the darkest and the brightest share of the tiles: a lamp, the sun or a black corner does not
    // set the exposure.
    constexpr float     METER_IGNORED_SHARE = 0.1f;
    // The luminance the mean is brought to: middle gray.
    constexpr float     METER_MIDDLE_GRAY   = 0.18f;

    // A camera's measurements: the GPU writes tiles, each frame slot copies them to its own buffer, and the CPU reads that
    // one when the slot's fence has passed.
    struct ExposureMeter
    {
        uint64_t        generation                          = 0;        // the camera handle's
        BufferHandle    tiles;
        BufferHandle    read[MAX_FRAMES_IN_FLIGHT];
        bool            measured[MAX_FRAMES_IN_FLIGHT]      = {};       // the slot's frame ran the pass
        uint32_t        resets[MAX_FRAMES_IN_FLIGHT]        = {};       // Camera::historyResets in that frame
        uint32_t        seenResets                          = 0;
        float           elapsed                             = 0.0f;     // seconds since the last measurement was read
        bool            started                             = false;    // a measurement has arrived since auto exposure went on
    };

    struct ExposureMeters
    {
        std::vector<ExposureMeter>  cameras;                            // by the camera's index
        std::vector<float>          values;                             // the tiles being read
        PipelineHandle              pipeline;
    };

    // The factor that brings the tiles' mean to middle gray, within the settings' limits. Reorders the tiles.
    float               getMeteredExposure(float* tiles, uint32_t count, const AutoExposure& settings);
    // One frame's step from the current factor to the metered one, in stops: after brightenSeconds or darkenSeconds 63 % of
    // the way is done.
    float               adaptExposure(float current, float metered, const AutoExposure& settings, float seconds);
    // What a camera's image is multiplied by: its exposure, times the factor auto exposure has reached.
    float               getShownExposure(const Camera& camera);

}
// clang-format on
