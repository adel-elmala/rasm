#include "renderer/autoExposure.h"

#include "doctest/doctest.h"

#include <cmath>
#include <vector>

using namespace rasm;

TEST_CASE("Auto exposure brings the mean brightness to middle gray")
{
    const AutoExposure settings = {.enabled = true};
    std::vector<float> tiles(METER_TILES, std::log2(0.36f));
    CHECK(getMeteredExposure(tiles.data(), METER_TILES, settings) == doctest::Approx(0.5f));

    // Half the image one stop under, half one stop over middle gray.
    for (uint32_t i = 0; i < METER_TILES; ++i)
        tiles[i] = std::log2(i % 2 == 0 ? 0.09f : 0.36f);
    CHECK(getMeteredExposure(tiles.data(), METER_TILES, settings) == doctest::Approx(1.0f).epsilon(0.001));
}

TEST_CASE("Auto exposure ignores a small lamp and a small black corner")
{
    const AutoExposure settings = {.enabled = true};
    std::vector<float> tiles(METER_TILES, std::log2(0.18f));
    for (uint32_t i = 0; i < METER_TILES / 20; ++i)
    {
        tiles[i] = 15.0f;
        tiles[METER_TILES - 1 - i] = -13.0f;
    }
    CHECK(getMeteredExposure(tiles.data(), METER_TILES, settings) == doctest::Approx(1.0f));
}

TEST_CASE("Auto exposure stays within its limits")
{
    const AutoExposure settings = {.enabled = true, .minimum = 0.5f, .maximum = 2.0f};
    std::vector<float> tiles(METER_TILES, -13.0f);
    CHECK(getMeteredExposure(tiles.data(), METER_TILES, settings) == 2.0f);
    tiles.assign(METER_TILES, 10.0f);
    CHECK(getMeteredExposure(tiles.data(), METER_TILES, settings) == 0.5f);
}

TEST_CASE("Auto exposure follows over time, each way at its own speed")
{
    const AutoExposure settings = {.enabled = true, .brightenSeconds = 1.0f, .darkenSeconds = 0.25f};
    // 63 % of 2 stops after the time of its direction.
    CHECK(std::log2(adaptExposure(1.0f, 4.0f, settings, 1.0f)) == doctest::Approx(2.0 * (1.0 - std::exp(-1.0))));
    CHECK(std::log2(adaptExposure(4.0f, 1.0f, settings, 0.25f)) == doctest::Approx(2.0 - 2.0 * (1.0 - std::exp(-1.0))));

    // The frame rate does not change the way: 60 steps of 1/60 s are one of 1 s.
    float exposure = 1.0f;
    for (int i = 0; i < 60; ++i)
        exposure = adaptExposure(exposure, 4.0f, settings, 1.0f / 60.0f);
    CHECK(exposure == doctest::Approx(adaptExposure(1.0f, 4.0f, settings, 1.0f)).epsilon(0.001));

    CHECK(adaptExposure(1.0f, 4.0f, {.brightenSeconds = 0.0f}, 0.001f) == 4.0f);
}

TEST_CASE("The shown exposure is the camera's times the metered one, while auto exposure is on")
{
    Camera camera = {};
    camera.exposure = 2.0f;
    camera.meteredExposure = 3.0f;
    CHECK(getShownExposure(camera) == 2.0f);
    camera.autoExposure.enabled = true;
    CHECK(getShownExposure(camera) == 6.0f);
}
