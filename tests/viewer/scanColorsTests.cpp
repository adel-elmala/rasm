#include "viewer/scanColors.h"

#include "rasm/colormap.h"

#include "doctest/doctest.h"

#include <set>
#include <tuple>

TEST_CASE("A scan offers only the colors that it has")
{
    viewer::ScanFacts scan;
    CHECK(viewer::hasColorMode(scan, viewer::ColorMode::HEIGHT));
    CHECK_FALSE(viewer::hasColorMode(scan, viewer::ColorMode::OWN));
    CHECK_FALSE(viewer::hasColorMode(scan, viewer::ColorMode::INTENSITY));
    CHECK_FALSE(viewer::hasColorMode(scan, viewer::ColorMode::CLASS));
    CHECK(viewer::getFirstColorMode(scan) == viewer::ColorMode::HEIGHT);

    scan.hasColors = true;
    scan.hasClasses = true;
    CHECK(viewer::getFirstColorMode(scan) == viewer::ColorMode::OWN);
    CHECK(viewer::hasColorMode(scan, viewer::ColorMode::CLASS));
    CHECK_FALSE(viewer::hasColorMode(scan, viewer::ColorMode::INTENSITY));
}

TEST_CASE("The classes have the names of the LAS specification")
{
    CHECK(viewer::getClassName(2) == "Ground");
    CHECK(viewer::getClassName(6) == "Building");
    CHECK(viewer::getClassName(9) == "Water");
    CHECK(viewer::getClassName(17) == "Bridge deck");
    CHECK(viewer::getClassName(22) == "Temporal exclusion");
    CHECK(viewer::getClassName(8) == "Class 8");
    CHECK(viewer::getClassName(64) == "Class 64");
    CHECK(viewer::getClassName(255) == "Class 255");
}

TEST_CASE("Every class has a color of its own")
{
    std::set<std::tuple<float, float, float>> colors;
    for (uint32_t c = 0; c < 256; ++c)
    {
        const glm::vec4 color = viewer::getClassColor(c);
        CHECK(color.a == 1.0f);
        colors.insert({color.r, color.g, color.b});
    }
    CHECK(colors.size() == 256);
}

TEST_CASE("The legend's colors go through the scene's tone curve")
{
    CHECK(viewer::getShownColor(glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)).r == doctest::Approx(0.0f));
    float last = -1.0f;
    for (const float gray : {0.01f, 0.1f, 0.18f, 0.5f, 1.0f})
    {
        const glm::vec4 shown = viewer::getShownColor(glm::vec4(gray, gray, gray, 1.0f));
        CHECK(shown.r == doctest::Approx(shown.g).epsilon(0.001));
        CHECK(shown.r == doctest::Approx(shown.b).epsilon(0.001));
        CHECK(shown.r > last);
        CHECK(shown.r < 1.0f);
        last = shown.r;
    }
}

TEST_CASE("A preset's color is its table's, linear")
{
    CHECK(rasm::getColormapColor(rasm::ColormapPreset::GRAY, 0.0f) == glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
    CHECK(rasm::getColormapColor(rasm::ColormapPreset::GRAY, 1.0f) == glm::vec4(1.0f));
    CHECK(rasm::getColormapColor(rasm::ColormapPreset::GRAY, 5.0f) == glm::vec4(1.0f));
    CHECK(rasm::getColormapColor(rasm::ColormapPreset::GRAY, 0.5f).r == doctest::Approx(0.2159f).epsilon(0.01));
    // Turbo's ends are a dark blue and a dark red.
    CHECK(rasm::getColormapColor(rasm::ColormapPreset::TURBO, 1.0f).r > rasm::getColormapColor(rasm::ColormapPreset::TURBO, 1.0f).b);
    CHECK(rasm::getColormapColor(rasm::ColormapPreset::TURBO, 0.0f).b > rasm::getColormapColor(rasm::ColormapPreset::TURBO, 0.0f).g);
}
