#include "scanColors.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace viewer
{
    namespace
    {
        struct PointClass
        {
            const char *name;
            uint32_t color; // 0xRRGGBB, as a screen shows it
        };

        // LAS 1.4 R15, table 17, by number. A class that it leaves free or no longer uses has no name.
        constexpr PointClass CLASSES[] = {
            {"Never classified", 0x9A9A9A},
            {"Unclassified", 0xC8C8C8},
            {"Ground", 0xB07A45},
            {"Low vegetation", 0xB5DB6C},
            {"Medium vegetation", 0x5FB548},
            {"High vegetation", 0x1F7A34},
            {"Building", 0xE0523F},
            {"Low noise", 0xFF3FD0},
            {nullptr, 0x8E7CC3},
            {"Water", 0x3D85E0},
            {"Rail", 0x7A4B9E},
            {"Road surface", 0x5E6670},
            {nullptr, 0xF0E08A},
            {"Wire guard", 0xF6C945},
            {"Wire conductor", 0xFFA51F},
            {"Transmission tower", 0x2FC4C4},
            {"Wire connector", 0xD9791A},
            {"Bridge deck", 0xF08FA8},
            {"High noise", 0xC23FFF},
            {"Overhead structure", 0x9BC4E8},
            {"Ignored ground", 0x7D5A36},
            {"Snow", 0xF4FAFF},
            {"Temporal exclusion", 0x4A4A7A},
        };

        float decodeSrgb(uint32_t value)
        {
            const float encoded = static_cast<float>(value) / 255.0f;
            return encoded <= 0.04045f ? encoded / 12.92f : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
        }
    }

    const char *getColorModeName(ColorMode mode)
    {
        constexpr const char *NAMES[] = {"Its colors", "Height", "Intensity", "Class"};
        return NAMES[static_cast<uint32_t>(mode)];
    }

    bool hasColorMode(const ScanFacts &scan, ColorMode mode)
    {
        const bool has[] = {scan.hasColors, true, scan.hasIntensities, scan.hasClasses};
        return has[static_cast<uint32_t>(mode)];
    }

    ColorMode getFirstColorMode(const ScanFacts &scan)
    {
        return scan.hasColors ? ColorMode::OWN : ColorMode::HEIGHT;
    }

    std::string getClassName(uint32_t pointClass)
    {
        const bool named = pointClass < std::size(CLASSES) && CLASSES[pointClass].name != nullptr;
        return named ? CLASSES[pointClass].name : "Class " + std::to_string(pointClass);
    }

    glm::vec4 getClassColor(uint32_t pointClass)
    {
        // A class without a color of its own gets one that differs from its neighbours'.
        const uint32_t color = pointClass < std::size(CLASSES) ? CLASSES[pointClass].color : (pointClass * 0x9E3779u & 0x7F7F7F) + 0x606060;
        return {decodeSrgb(color >> 16 & 255), decodeSrgb(color >> 8 & 255), decodeSrgb(color & 255), 1.0f};
    }

    glm::vec4 getShownColor(const glm::vec4 &color)
    {
        // The same numbers as in agx.slang.
        constexpr double INSET[3][3] = {{0.842479062253094, 0.0784335999999992, 0.0792237451477643},
                                        {0.0423282422610123, 0.878468636469772, 0.0791661274605434},
                                        {0.0423756549057051, 0.0784336, 0.879142973793104}};
        constexpr double OUTSET[3][3] = {{1.19687900512017, -0.0980208811401368, -0.0990297440797205},
                                         {-0.0528968517574562, 1.15190312990417, -0.0989611768448433},
                                         {-0.0529716355144438, -0.0980434501171241, 1.15107367264116}};
        constexpr double MIN_EV = -12.47393;
        constexpr double MAX_EV = 4.026069;
        double curved[3];
        for (int i = 0; i < 3; ++i)
        {
            const double light = INSET[i][0] * color.r + INSET[i][1] * color.g + INSET[i][2] * color.b;
            const double x = (std::clamp(std::log2(std::max(light, 1e-10)), MIN_EV, MAX_EV) - MIN_EV) / (MAX_EV - MIN_EV);
            curved[i] = ((((((15.5 * x - 40.14) * x + 31.96) * x - 6.868) * x + 0.4298) * x + 0.1191) * x) - 0.00232;
        }
        glm::vec4 shown(1.0f);
        for (int i = 0; i < 3; ++i)
            shown[i] = static_cast<float>(std::pow(std::clamp(OUTSET[i][0] * curved[0] + OUTSET[i][1] * curved[1] + OUTSET[i][2] * curved[2], 0.0, 1.0), 2.2));
        return shown;
    }

    const char *getHeightUnitName(const ScanFacts &scan)
    {
        if (!isConverted(scan.system))
            return "";
        const double unit = scan.earthCentered ? scan.system.unit : scan.system.heightUnit;
        return std::abs(unit - 1.0) < 1e-9 ? "m" : std::abs(unit - 0.3048) < 1e-5 ? "ft"
                                                                                  : "";
    }
}
