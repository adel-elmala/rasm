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
        // The points that the box and the range are measured from, and the nodes they are read from in a level of a COPC file.
        constexpr size_t MEASURED_POINTS = 100000;
        constexpr size_t MEASURED_NODES = 100;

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

        // Along the scan's up: above the middle of an Earth-centered scan, else z as the file has it.
        double getHeight(const Scan &scan, const glm::dvec3 &position)
        {
            return scan.earthCentered ? glm::dot(position - scan.viewCenter, scan.up) : position.z;
        }

        // What the view needs to know, measured from the points: all of them, or an even part of them.
        void measureScan(const rasm::PointCloudData &cloud, bool geocentric, Scan &scan)
        {
            // Many programs write a format with colors and leave them black.
            scan.hasColors = std::any_of(cloud.colors.begin(), cloud.colors.end(), [](uint32_t color)
                                         { return (color & 0xFFFFFFu) != 0; });
            // The view's box without the outermost points. From the points, not from the octree's root: one stray point far
            // away leaves the root only a few points of the scan.
            const size_t step = std::max<size_t>(1, cloud.positions.size() / MEASURED_POINTS);
            std::vector<double> values;
            glm::dvec3 low;
            glm::dvec3 high;
            for (int axis = 0; axis < 3; ++axis)
            {
                values.clear();
                for (size_t i = 0; i < cloud.positions.size(); i += step)
                    values.push_back(cloud.positions[i][axis]);
                getInnerRange(values, low[axis], high[axis]);
            }
            scan.viewCenter = 0.5 * (low + high);
            scan.viewRadius = std::max(0.5 * glm::length(high - low), 0.5);

            // Earth-centered coordinates: up is the ellipsoid's normal at the scan, and a height is measured along it.
            scan.earthCentered = geocentric && glm::length(scan.viewCenter) > 0.5 * POLAR_RADIUS;
            if (scan.earthCentered)
            {
                const glm::dvec3 center = scan.viewCenter;
                const double equator = EQUATOR_RADIUS * EQUATOR_RADIUS;
                scan.up = glm::normalize(glm::dvec3(center.x / equator, center.y / equator, center.z / (POLAR_RADIUS * POLAR_RADIUS)));
                const glm::dvec3 east = glm::cross(glm::dvec3(0.0, 0.0, 1.0), scan.up);
                scan.north = glm::length(east) > 1e-6 ? glm::cross(scan.up, glm::normalize(east)) : glm::dvec3(1.0, 0.0, 0.0);
            }
            values.clear();
            for (size_t i = 0; i < cloud.positions.size(); i += step)
                values.push_back(getHeight(scan, cloud.positions[i]));
            double lowest = 0.0;
            double highest = 0.0;
            getInnerRange(values, lowest, highest);
            scan.heights = {.min = static_cast<float>(lowest), .max = static_cast<float>(std::max(highest, lowest + 0.01))};
        }

        bool isReadable(const std::string &coordinateSystem, SystemKind &kind, std::string &error)
        {
            kind = getSystemKind(coordinateSystem);
            if (kind == SystemKind::DEGREES)
                error = "This file's positions are longitudes and latitudes in degrees, which the viewer does not convert yet.";
            return kind != SystemKind::DEGREES;
        }

        // Whole levels of the file's tree until there are enough points: a level covers all of the scan, a part of one does not.
        void readSample(const rasm::CopcFile &file, rasm::PointCloudData &sample)
        {
            const std::vector<rasm::PointCloudNode> &nodes = file.getNodes();
            for (size_t first = 0; first < nodes.size() && sample.positions.size() < MEASURED_POINTS;)
            {
                size_t end = first;
                uint64_t levelPoints = 0;
                for (; end < nodes.size() && nodes[end].level == nodes[first].level; ++end)
                    levelPoints += nodes[end].pointCount;
                const size_t nodeStep = 1 + (end - first) / MEASURED_NODES;
                const auto pointStep = static_cast<size_t>(1 + levelPoints / nodeStep / MEASURED_POINTS);
                for (size_t n = first; n < end; n += nodeStep)
                {
                    rasm::PointCloudData node;
                    if (!file.readNode(static_cast<uint32_t>(n), rasm::PointCloudScalar::NONE, node))
                        continue; // the rest may be fine
                    for (size_t i = 0; i < node.positions.size(); i += pointStep)
                    {
                        sample.positions.push_back(node.positions[i]);
                        if (!node.colors.empty())
                            sample.colors.push_back(node.colors[i]);
                    }
                }
                first = end;
            }
        }

        // The file stays open in scan.file.
        bool readCopc(std::unique_ptr<rasm::CopcFile> file, Scan &scan, std::string &error)
        {
            const rasm::CopcInfo &info = file->getInfo();
            SystemKind kind = SystemKind::PROJECTED;
            if (!isReadable(info.coordinateSystem, kind, error))
                return false;
            rasm::PointCloudData sample;
            readSample(*file, sample);
            scan.size = info.boundsMax - info.boundsMin;
            if (sample.positions.empty())
            {
                error = "This file is damaged: its points could not be read.";
                return false;
            }
            const bool finite = std::all_of(sample.positions.begin(), sample.positions.end(), [](const glm::dvec3 &p)
                                            { return std::isfinite(p.x + p.y + p.z); });
            if (!finite || !std::isfinite(scan.size.x + scan.size.y + scan.size.z))
            {
                error = "This file has points at impossible positions.";
                return false;
            }
            scan.format = "COPC, point format " + std::to_string(info.pointFormat);
            scan.coordinateSystem = getSystemName(info.coordinateSystem);
            scan.pointCount = info.pointCount;
            measureScan(sample, kind == SystemKind::GEOCENTRIC, scan);
            scan.file = std::move(file);
            return true;
        }
    }

    bool readScan(rasm::Engine &engine, const std::string &path, Scan &scan, std::string &error)
    {
        scan.path = path;
        // Not through std::filesystem, which throws on Windows for a name that is not UTF-8 (argv's code page).
        scan.name = path.substr(path.find_last_of("/\\") + 1);
        // A COPC file is a LAZ file too: one whose tree is broken is read like any other.
        std::unique_ptr<rasm::CopcFile> file = std::make_unique<rasm::CopcFile>();
        std::string notCopc;
        if (file->open(engine.resolveAssetPath(path), notCopc))
            return readCopc(std::move(file), scan, error);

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
        SystemKind kind = SystemKind::PROJECTED;
        if (!isReadable(cloud.coordinateSystem, kind, error))
            return false;
        scan.format = std::string(cloud.compressed ? "LAZ" : "LAS") + " 1." + std::to_string(cloud.versionMinor) + ", point format " + std::to_string(cloud.pointFormat);
        scan.coordinateSystem = getSystemName(cloud.coordinateSystem);
        scan.pointCount = cloud.positions.size();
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
        measureScan(cloud, kind == SystemKind::GEOCENTRIC, scan);
        for (size_t i = 0; scan.earthCentered && i < cloud.positions.size(); ++i)
            cloud.scalars[i] = static_cast<float>(getHeight(scan, cloud.positions[i]));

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

    const std::vector<rasm::PointCloudNode> &getNodes(const Scan &scan)
    {
        return scan.file ? scan.file->getNodes() : scan.octree.nodes;
    }

    bool buildNode(const Scan &scan, uint32_t node, std::vector<rasm::MeshBuild> &chunks)
    {
        chunks.clear();
        if (!scan.file)
        {
            chunks.push_back(rasm::buildPointCloudChunk(rasm::getPointCloudNodeChunk(scan.octree, node)));
            return true;
        }
        rasm::PointCloudData cloud;
        if (!scan.file->readNode(node, rasm::PointCloudScalar::NONE, cloud))
            return false;
        const auto count = static_cast<uint32_t>(cloud.positions.size());
        const rasm::PointCloudNode &record = getNodes(scan)[node];
        std::vector<glm::vec3> positions(count);
        std::vector<float> heights(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            positions[i] = glm::vec3(cloud.positions[i] - record.center);
            heights[i] = static_cast<float>(getHeight(scan, cloud.positions[i]));
        }
        // Never sparser than its parent, whose points lie twice as far apart: a few points at the edge are no surface.
        const float parentSpacing = 2.0f * record.spacing;
        const float measured = rasm::measurePointSpacing(positions.data(), count);
        const float spacing = measured > 0.0f ? std::min(measured, parentSpacing) : parentSpacing;
        for (uint32_t first = 0; first < count; first += rasm::MAX_POINT_CHUNK_POINTS)
        {
            chunks.push_back(rasm::buildPointCloudChunk({.positions = positions.data() + first,
                                                         .colors = scan.hasColors ? cloud.colors.data() + first : nullptr,
                                                         .scalars = heights.data() + first,
                                                         .count = std::min(count - first, rasm::MAX_POINT_CHUNK_POINTS),
                                                         .spacing = spacing}));
            if (!chunks.back().isValid()) // points too far away to be offsets from the node
            {
                chunks.clear();
                return false;
            }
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
