#include "scan.h"

#include <algorithm>
#include <filesystem>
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

        // Longitude and latitude in degrees, in WKT 1 or 2: a geographic system that no projection is made from.
        bool isInDegrees(const std::string &wkt)
        {
            return (contains(wkt, "GEOGCS[") || contains(wkt, "GEOGCRS[")) && !contains(wkt, "PROJCS[") && !contains(wkt, "PROJCRS[");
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

        // The view's box and the height range, from the octree's root: an even sample of the scan.
        void measureInnerPoints(Scan &scan)
        {
            const rasm::PointCloudNode &root = scan.octree.nodes[0];
            glm::dvec3 low(0.0);
            glm::dvec3 high(0.0);
            std::vector<double> values(root.pointCount);
            for (int axis = 0; axis < 3; ++axis)
            {
                for (uint32_t i = 0; i < root.pointCount; ++i)
                    values[i] = scan.octree.positions[root.firstPoint + i][axis];
                getInnerRange(values, low[axis], high[axis]);
            }
            scan.viewCenter = root.center + 0.5 * (low + high);
            scan.viewRadius = std::max(0.5 * glm::length(high - low), 0.5);
            for (uint32_t i = 0; i < root.pointCount; ++i)
                values[i] = scan.octree.scalars[root.firstPoint + i];
            getInnerRange(values, low.x, high.x);
            scan.heights = {.min = static_cast<float>(low.x), .max = static_cast<float>(std::max(high.x, low.x + 0.01))};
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
        if (isInDegrees(cloud.coordinateSystem))
        {
            error = "This file's positions are longitudes and latitudes in degrees, which the viewer does not convert yet.";
            return false;
        }

        scan.path = path;
        const std::u8string name = std::filesystem::path(std::u8string(path.begin(), path.end())).filename().u8string();
        scan.name = std::string(name.begin(), name.end());
        scan.format = std::string(cloud.compressed ? "LAZ" : "LAS") + " 1." + std::to_string(cloud.versionMinor) + ", point format " + std::to_string(cloud.pointFormat);
        scan.coordinateSystem = getSystemName(cloud.coordinateSystem);
        scan.pointCount = cloud.positions.size();
        scan.hasColors = !cloud.colors.empty();
        scan.size = cloud.boundsMax - cloud.boundsMin;
        // Earth-centered coordinates: up is the ellipsoid's normal at the scan, and a height is measured along it, from
        // the first point.
        if (cloud.coordinateSystem.starts_with("GEOCCS["))
        {
            const glm::dvec3 origin = cloud.positions[0];
            const double equator = EQUATOR_RADIUS * EQUATOR_RADIUS;
            scan.up = glm::normalize(glm::dvec3(origin.x / equator, origin.y / equator, origin.z / (POLAR_RADIUS * POLAR_RADIUS)));
            const glm::dvec3 east = glm::cross(glm::dvec3(0.0, 0.0, 1.0), scan.up);
            scan.north = glm::length(east) > 1e-6 ? glm::cross(scan.up, glm::normalize(east)) : glm::dvec3(1.0, 0.0, 0.0);
            for (size_t i = 0; i < cloud.positions.size(); ++i)
                cloud.scalars[i] = static_cast<float>(glm::dot(cloud.positions[i] - origin, scan.up));
        }

        if (!rasm::buildPointCloudOctree({.positions = cloud.positions.data(),
                                          .colors = scan.hasColors ? cloud.colors.data() : nullptr,
                                          .scalars = cloud.scalars.data(),
                                          .count = static_cast<uint32_t>(cloud.positions.size())},
                                         scan.octree))
        {
            error = "This file has points at impossible positions.";
            return false;
        }
        measureInnerPoints(scan);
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
                                 std::unique_ptr<Scan> scan = std::make_unique<Scan>();
                                 if (readScan(engine, path, *scan, resultError))
                                     result = std::move(scan);
                                 done = true; });
    }
}
