#include "measure.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>

namespace viewer
{
    namespace
    {
        // The ground's metres in one of the projection's, to the east and to the north.
        glm::dvec2 getGroundScale(const CoordinateSystem &system, const glm::dvec3 &position)
        {
            if (system.projection != Projection::WEB_MERCATOR)
                return glm::dvec2(1.0);
            const CoordinateSystem earth; // WGS 84's ellipsoid
            const double latitude = toEarth(system, position).y;
            const double eccentricity2 = earth.flattening * (2.0 - earth.flattening);
            const double w = 1.0 - eccentricity2 * std::sin(latitude) * std::sin(latitude);
            const double across = earth.radius / std::sqrt(w);
            const double along = across * (1.0 - eccentricity2) / w;
            return std::cos(latitude) / system.scale * glm::dvec2(across, along);
        }

        double cross(const glm::dvec2 &a, const glm::dvec2 &b)
        {
            return a.x * b.y - a.y * b.x;
        }

        // Whether the segments ab and cd cross. Touching is not crossing.
        bool isCrossing(const glm::dvec2 &a, const glm::dvec2 &b, const glm::dvec2 &c, const glm::dvec2 &d)
        {
            return cross(b - a, c - a) * cross(b - a, d - a) < 0.0 && cross(d - c, a - c) * cross(d - c, b - c) < 0.0;
        }

        // Seen along the way the corners face. Their normals' sum does not tell it: an outline like an 8 has nearly none.
        bool isOutlineCrossed(const std::vector<glm::dvec3> &corners)
        {
            const size_t count = corners.size();
            glm::dvec3 largest(0.0);
            for (size_t i = 0; i < count; ++i)
            {
                const glm::dvec3 normal = glm::cross(corners[i], corners[(i + 1) % count]);
                largest = glm::length(normal) > glm::length(largest) ? normal : largest;
            }
            glm::dvec3 facing(0.0);
            for (size_t i = 0; i < count; ++i)
            {
                const glm::dvec3 normal = glm::cross(corners[i], corners[(i + 1) % count]);
                facing += glm::dot(normal, largest) < 0.0 ? -normal : normal;
            }
            if (!(glm::length(facing) > 0.0))
                return false;
            facing = glm::normalize(facing);
            // Corners on trees and roofs tilt it. What lies more than it stands is seen from above, as on a map.
            if (std::abs(facing.z) > 0.5)
                facing = glm::dvec3(0.0, 0.0, 1.0);
            const glm::dvec3 right = glm::normalize(glm::cross(std::abs(facing.z) < 0.9 ? glm::dvec3(0.0, 0.0, 1.0) : glm::dvec3(1.0, 0.0, 0.0), facing));
            const glm::dvec3 up = glm::cross(facing, right);
            std::vector<glm::dvec2> flat;
            for (const glm::dvec3 &corner : corners)
                flat.emplace_back(glm::dot(corner, right), glm::dot(corner, up));
            for (size_t i = 0; i < count; ++i)
            {
                for (size_t j = i + 2; j < count; ++j)
                {
                    if (isCrossing(flat[i], flat[i + 1], flat[j], flat[(j + 1) % count]))
                        return true;
                }
            }
            return false;
        }

        // "1,234,567.8"
        std::string formatNumber(double value, int decimals)
        {
            char digits[352]; // the largest double has 309 digits
            std::snprintf(digits, sizeof(digits), "%.*f", decimals, value);
            std::string text = digits;
            if (text.find_first_of("123456789") == std::string::npos && text[0] == '-')
                text.erase(0, 1);
            const size_t first = text[0] == '-' ? 1 : 0;
            for (size_t at = std::min(text.find('.'), text.size()); at > first + 3; at -= 3)
                text.insert(at - 3, ",");
            return text;
        }
    }

    std::vector<glm::dvec3> getOffsets(const CoordinateSystem &system, const std::vector<glm::dvec3> &points)
    {
        // From the first point: a sum of large coordinates loses their last digits.
        glm::dvec3 middle(0.0);
        for (const glm::dvec3 &point : points)
            middle += (point - points[0]) / static_cast<double>(points.size());
        std::vector<glm::dvec3> offsets;
        for (const glm::dvec3 &point : points)
            offsets.push_back((point - points[0]) - middle);
        if (points.empty() || !isConverted(system))
            return offsets;
        if (system.projection == Projection::GEOCENTRIC)
        {
            const glm::dvec3 earth = toEarth(system, points[0] + middle);
            const glm::dvec3 east(-std::sin(earth.x), std::cos(earth.x), 0.0);
            const glm::dvec3 up(std::cos(earth.y) * std::cos(earth.x), std::cos(earth.y) * std::sin(earth.x), std::sin(earth.y));
            const glm::dvec3 north = glm::cross(up, east);
            for (glm::dvec3 &offset : offsets)
                offset = glm::dvec3(glm::dot(offset, east), glm::dot(offset, north), glm::dot(offset, up));
            return offsets;
        }
        const glm::dvec3 scale(getGroundScale(system, points[0] + middle), system.heightUnit / system.unit);
        for (glm::dvec3 &offset : offsets)
            offset *= scale;
        return offsets;
    }

    DistanceValues measureDistance(const CoordinateSystem &system, const glm::dvec3 &from, const glm::dvec3 &to)
    {
        const std::vector<glm::dvec3> offsets = getOffsets(system, {from, to});
        const glm::dvec3 step = offsets[1] - offsets[0];
        return {.straight = glm::length(step), .horizontal = glm::length(glm::dvec2(step)), .height = step.z};
    }

    AreaValues measureArea(const CoordinateSystem &system, const std::vector<glm::dvec3> &corners)
    {
        const std::vector<glm::dvec3> offsets = getOffsets(system, corners);
        glm::dvec3 sum(0.0); // twice the area's normal (Newell), so its part along up is the area from above
        double outline = 0.0;
        for (size_t i = 0; i < offsets.size(); ++i)
        {
            const glm::dvec3 &next = offsets[(i + 1) % offsets.size()];
            sum += glm::cross(offsets[i], next);
            outline += glm::length(next - offsets[i]);
        }
        return {.fromAbove = 0.5 * std::abs(sum.z), .sloped = 0.5 * glm::length(sum), .outline = outline, .crossed = isOutlineCrossed(offsets)};
    }

    std::string formatLength(double length, const char *unit)
    {
        return formatNumber(length, std::abs(length) < 10.0 ? 3 : 2) + (*unit != '\0' ? " " : "") + unit;
    }

    std::string formatArea(double area, const char *unit)
    {
        const std::string number = formatNumber(area, area < 100.0 ? 2 : 1);
        return *unit != '\0' ? number + " " + unit + "\u00B2" : number;
    }

    bool parseMeasurement(const std::string &text, Measurement &measurement)
    {
        measurement = {};
        const char *at = text.c_str();
        for (;;)
        {
            glm::dvec3 point(0.0);
            for (int axis = 0; axis < 3; ++axis)
            {
                char *end = nullptr;
                point[axis] = std::strtod(at, &end);
                if (end == at || !std::isfinite(point[axis]) || (axis < 2 && *end != ','))
                    return false;
                at = axis < 2 ? end + 1 : end;
            }
            measurement.points.push_back(point);
            if (*at == '\0')
                break;
            if (*at++ != '/')
                return false;
        }
        measurement.area = measurement.points.size() > 2;
        return measurement.points.size() > 1;
    }
}
