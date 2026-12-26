#include "scan.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <utility>
#include <vector>

namespace viewer
{
    namespace
    {
        constexpr double EQUATOR_RADIUS = 6378137.0;
        constexpr double POLAR_RADIUS = 6356752.314245;
        // The part of the points left out at each end of the view's box and of the height range.
        constexpr double OUTLIERS = 0.01;
        // The points that the box and the range are measured from.
        constexpr size_t MEASURED_POINTS = 100000;

        enum class SystemKind
        {
            PROJECTED, // or unknown: x and y on a plane, z up
            GEOCENTRIC,
            DEGREES,
        };
    }

    namespace
    {
        // The first quoted text of a WKT, which is the system's name.
        std::string getSystemName(const std::string &wkt)
        {
            const size_t begin = wkt.find('"');
            const size_t end = begin != std::string::npos ? wkt.find('"', begin + 1) : std::string::npos;
            return end != std::string::npos ? wkt.substr(begin + 1, end - begin - 1) : std::string();
        }

        bool contains(const std::string &text, const char *part)
        {
            return text.find(part) != std::string::npos;
        }

        // From the keywords of WKT 1 or 2, also of a system inside a compound or a bound one.
        SystemKind getSystemKind(const std::string &wkt)
        {
            std::string text;
            for (const char c : wkt)
            {
                if (std::isspace(static_cast<unsigned char>(c)) == 0)
                    text.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            }
            if (contains(text, "PROJCS[") || contains(text, "PROJCRS[") || contains(text, "PROJECTEDCRS["))
                return SystemKind::PROJECTED;
            if (contains(text, "GEOCCS[") || ((contains(text, "GEODCRS[") || contains(text, "GEODETICCRS[")) && contains(text, "CS[CARTESIAN")))
                return SystemKind::GEOCENTRIC;
            const bool degrees = contains(text, "GEOGCS[") || contains(text, "GEOGCRS[") || contains(text, "GEOGRAPHICCRS[") || contains(text, "CS[ELLIPSOIDAL");
            return degrees ? SystemKind::DEGREES : SystemKind::PROJECTED;
        }

        // The values without OUTLIERS of them at each end. Reorders them.
        void getInnerRange(std::vector<double> &values, double &low, double &high)
        {
            const auto skipped = static_cast<size_t>(OUTLIERS * static_cast<double>(values.size()));
            const auto lowest = values.begin() + static_cast<ptrdiff_t>(skipped);
            const auto highest = values.end() - 1 - static_cast<ptrdiff_t>(skipped);
            std::nth_element(values.begin(), lowest, values.end());
            low = *lowest;
            std::nth_element(values.begin(), highest, values.end());
            high = *highest;
        }

        // Every step-th point's coordinate along axis, which may be any direction.
        void getHeights(const rasm::PointCloudData &cloud, const glm::dvec3 &origin, const glm::dvec3 &axis, std::vector<double> &values)
        {
            const size_t step = std::max<size_t>(1, cloud.positions.size() / MEASURED_POINTS);
            values.clear();
            for (size_t i = 0; i < cloud.positions.size(); i += step)
                values.push_back(glm::dot(cloud.positions[i] - origin, axis));
        }
    }

    bool readScan(rasm::Engine &engine, const std::string &path, Scan &scan, std::string &error)
    {
        rasm::PointCloudData cloud;
        if (!engine.loadPointCloud(path, cloud, {.scalar = rasm::PointCloudScalar::ELEVATION}))
        {
            error = "This file could not be opened: " + cloud.error + ".";
            return false;
        }
        if (cloud.positions.empty())
        {
            error = "This file has no points.";
            return false;
        }
        const SystemKind kind = getSystemKind(cloud.coordinateSystem);
        if (kind == SystemKind::DEGREES)
        {
            error = "This file's positions are longitudes and latitudes in degrees, which the viewer does not convert yet.";
            return false;
        }

        scan.path = path;
        // Not through std::filesystem, which throws on Windows for a name that is not UTF-8 (argv's code page).
        scan.name = path.substr(path.find_last_of("/\\") + 1);
        scan.format = std::string(cloud.compressed ? "LAZ" : "LAS") + " 1." + std::to_string(cloud.versionMinor) + ", point format " + std::to_string(cloud.pointFormat);
        scan.coordinateSystem = getSystemName(cloud.coordinateSystem);
        scan.pointCount = cloud.positions.size();
        // Many programs write a format with colors and leave them black.
        scan.hasColors = std::any_of(cloud.colors.begin(), cloud.colors.end(), [](uint32_t color)
                                     { return (color & 0xFFFFFFu) != 0; });
        glm::dvec3 low = cloud.positions[0];
        glm::dvec3 high = cloud.positions[0];
        for (const glm::dvec3 &position : cloud.positions)
        {
            low = glm::min(low, position);
            high = glm::max(high, position);
        }
        scan.size = high - low;
        if (!std::isfinite(scan.size.x + scan.size.y + scan.size.z))
        {
            error = "This file has points at impossible positions.";
            return false;
        }

        // The view's box without the outermost points. From the points, not from the octree's root: one stray point far
        // away leaves the root only a few points of the scan.
        std::vector<double> values;
        for (int axis = 0; axis < 3; ++axis)
        {
            glm::dvec3 direction(0.0);
            direction[axis] = 1.0;
            getHeights(cloud, glm::dvec3(0.0), direction, values);
            getInnerRange(values, low[axis], high[axis]);
        }
        scan.viewCenter = 0.5 * (low + high);
        scan.viewRadius = std::max(0.5 * glm::length(high - low), 0.5);

        // Earth-centered coordinates: up is the ellipsoid's normal at the scan, and a height is measured along it.
        if (kind == SystemKind::GEOCENTRIC && glm::length(scan.viewCenter) > 0.5 * POLAR_RADIUS)
        {
            const glm::dvec3 center = scan.viewCenter;
            const double equator = EQUATOR_RADIUS * EQUATOR_RADIUS;
            scan.up = glm::normalize(glm::dvec3(center.x / equator, center.y / equator, center.z / (POLAR_RADIUS * POLAR_RADIUS)));
            const glm::dvec3 east = glm::cross(glm::dvec3(0.0, 0.0, 1.0), scan.up);
            scan.north = glm::length(east) > 1e-6 ? glm::cross(scan.up, glm::normalize(east)) : glm::dvec3(1.0, 0.0, 0.0);
            for (size_t i = 0; i < cloud.positions.size(); ++i)
                cloud.scalars[i] = static_cast<float>(glm::dot(cloud.positions[i] - center, scan.up));
            getHeights(cloud, center, scan.up, values);
        }
        double lowest = 0.0;
        double highest = 0.0;
        getInnerRange(values, lowest, highest); // the last axis' values are z, or the heights above
        scan.heights = {.min = static_cast<float>(lowest), .max = static_cast<float>(std::max(highest, lowest + 0.01))};

        if (!rasm::buildPointCloudOctree({.positions = cloud.positions.data(),
                                          .colors = scan.hasColors ? cloud.colors.data() : nullptr,
                                          .scalars = cloud.scalars.data(),
                                          .count = static_cast<uint32_t>(cloud.positions.size())},
                                         scan.octree))
        {
            error = "This file has points at impossible positions.";
            return false;
        }
        return true;
    }

    ScanReader::ScanReader(rasm::Engine &engine) : engine(engine)
    {
    }

    ScanReader::~ScanReader()
    {
        if (thread.joinable())
            thread.join();
    }

    void ScanReader::open(const std::string &file)
    {
        if (file.empty())
            return;
        if (path.empty())
            start(file);
        else
            nextPath = file;
    }

    const std::string &ScanReader::getPath() const
    {
        return nextPath.empty() ? path : nextPath;
    }

    bool ScanReader::update(std::unique_ptr<Scan> &scan, std::string &error)
    {
        if (path.empty() || !done)
            return false;
        thread.join();
        path.clear();
        if (!nextPath.empty())
        {
            start(std::exchange(nextPath, {}));
            return false;
        }
        scan = std::move(result);
        error = std::move(resultError);
        return true;
    }

    void ScanReader::start(const std::string &file)
    {
        path = file;
        done = false;
        result.reset();
        resultError.clear();
        thread = std::thread([this]()
                             {
                                 rasm::lowerThreadPriority();
                                 // A scan can ask for more memory than there is.
                                 try
                                 {
                                     std::unique_ptr<Scan> scan = std::make_unique<Scan>();
                                     if (readScan(engine, path, *scan, resultError))
                                         result = std::move(scan);
                                 }
                                 catch (const std::exception &)
                                 {
                                     resultError = "This scan does not fit in this computer's memory.";
                                 }
                                 done = true; });
    }
}
