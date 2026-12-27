#include "scan.h"
#include "sortedFiles.h"

#include "rasm/copcWriter.h"

#include <algorithm>
#include <cmath>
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
        constexpr rasm::PointCloudLoadOptions SCALARS = {.scalar = rasm::PointCloudScalar::INTENSITY, .moreScalars = {rasm::PointCloudScalar::CLASSIFICATION}};
        // The disk space that sorting a point takes, in the temporary file and the copy.
        constexpr uint64_t SORTING_BYTES = 70;
#if defined(__EMSCRIPTEN__)
        // The sorted copy, its temporary file and the points at hand share the page's memory: 3.5 GB for this many points.
        constexpr uint64_t SORTING_MEMORY = 256ull << 20;
        constexpr uint64_t MAX_SORTED_POINTS = 30000000;
#else
        constexpr uint64_t SORTING_MEMORY = 1ull << 30;
        constexpr uint64_t MAX_SORTED_POINTS = UINT64_MAX;
#endif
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

        // The lowest point of each cell of a square around the scan, without the stray returns under scan.lowest.
        void findGround(const rasm::PointCloudData &cloud, Scan &scan)
        {
            // A little larger than the scan: the cells at the edge have no points.
            scan.groundReach = 1.2 * scan.viewRadius;
            scan.ground.fill(glm::vec3(std::numeric_limits<float>::quiet_NaN()));
            std::vector<double> lowest(scan.ground.size(), std::numeric_limits<double>::max());
            const glm::dvec3 east = glm::cross(scan.north, scan.up);
            for (const glm::dvec3 &position : cloud.positions)
            {
                const glm::dvec3 offset = position - scan.viewCenter;
                const glm::dvec2 cell = (glm::dvec2(glm::dot(offset, east), glm::dot(offset, scan.north)) / scan.groundReach + 1.0) * (0.5 * GROUND_CELLS);
                const double height = getHeight(scan, position);
                if (!(cell.x >= 0.0 && cell.y >= 0.0 && cell.x < GROUND_CELLS && cell.y < GROUND_CELLS) || height < scan.lowest)
                    continue;
                const size_t index = static_cast<size_t>(cell.y) * GROUND_CELLS + static_cast<size_t>(cell.x);
                if (height >= lowest[index])
                    continue;
                lowest[index] = height;
                scan.ground[index] = glm::vec3(offset);
            }
        }

        // What the view needs to know, measured from an even part of the points.
        void measureScan(const rasm::PointCloudData &cloud, const CoordinateSystem &system, Scan &scan)
        {
            // Many programs write a format with colors and leave them black.
            scan.hasColors = std::any_of(cloud.colors.begin(), cloud.colors.end(), [](uint32_t color)
                                         { return (color & 0xFFFFFFu) != 0; });
            // The view's box without the outermost points. From the points, not from the octree's root: one stray point far
            // away leaves the root only a few points of the scan.
            std::vector<double> values;
            glm::dvec3 low;
            glm::dvec3 high;
            for (int axis = 0; axis < 3; ++axis)
            {
                values.clear();
                for (const glm::dvec3 &position : cloud.positions)
                    values.push_back(position[axis]);
                getInnerRange(values, low[axis], high[axis]);
            }
            scan.viewCenter = 0.5 * (low + high);
            scan.viewRadius = std::max(0.5 * glm::length(high - low), 0.5);

            // Earth-centered coordinates: up is the ellipsoid's normal at the scan, and a height is measured along it.
            scan.earthCentered = system.projection == Projection::GEOCENTRIC && system.unit * glm::length(scan.viewCenter) > 0.5 * POLAR_RADIUS;
            if (scan.earthCentered)
            {
                const glm::dvec3 center = scan.viewCenter;
                const double equator = EQUATOR_RADIUS * EQUATOR_RADIUS;
                scan.up = glm::normalize(glm::dvec3(center.x / equator, center.y / equator, center.z / (POLAR_RADIUS * POLAR_RADIUS)));
                const glm::dvec3 east = glm::cross(glm::dvec3(0.0, 0.0, 1.0), scan.up);
                scan.north = glm::length(east) > 1e-6 ? glm::cross(scan.up, glm::normalize(east)) : glm::dvec3(1.0, 0.0, 0.0);
            }
            // Numbers that are no place on Earth in the system they name are on no map.
            if ((system.projection != Projection::GEOCENTRIC || scan.earthCentered) && isOnEarth(system, scan.viewCenter))
                scan.system = system;
            // Two scalars a point: its intensity and its class. Classes 0 and 1 are for points that nobody classified.
            values.clear();
            for (size_t i = 0; i < cloud.positions.size(); ++i)
            {
                values.push_back(cloud.scalars[2 * i]);
                scan.hasClasses = scan.hasClasses || cloud.scalars[2 * i + 1] > 1.0f;
            }
            double darkest = 0.0;
            double brightest = 0.0;
            getInnerRange(values, darkest, brightest);
            scan.hasIntensities = brightest > darkest;
            scan.intensities = {.min = static_cast<float>(darkest), .max = static_cast<float>(brightest)};
            values.clear();
            for (const glm::dvec3 &position : cloud.positions)
                values.push_back(getHeight(scan, position));
            double lowest = 0.0;
            double highest = 0.0;
            getInnerRange(values, lowest, highest);
            const auto base = values.begin() + static_cast<ptrdiff_t>(values.size() / 1000);
            std::nth_element(values.begin(), base, values.end());
            scan.lowest = *base;
            findGround(cloud, scan);
            scan.heights = {.min = static_cast<float>(lowest), .max = static_cast<float>(std::max(highest, lowest + 0.01))};
        }

        bool isReadable(const CoordinateSystem &system, std::string &error)
        {
            if (system.projection == Projection::DEGREES)
                error = "This file's positions are longitudes and latitudes in degrees, which the viewer does not convert yet.";
            return system.projection != Projection::DEGREES;
        }

        // Whole levels of the file's tree until there are enough points: a level covers all of the scan, a part of one does not.
        // It stops when a read from the web fails, which readWebScan looks at.
        void readSample(const rasm::CopcFile &file, const HttpFile *web, rasm::PointCloudData &sample)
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
                    if (!file.readNode(static_cast<uint32_t>(n), SCALARS, node))
                    {
                        if (web != nullptr && !web->getFailure().empty())
                            return;
                        continue; // the rest may be fine
                    }
                    for (size_t i = 0; i < node.positions.size(); i += pointStep)
                    {
                        sample.positions.push_back(node.positions[i]);
                        sample.scalars.insert(sample.scalars.end(), {node.scalars[2 * i], node.scalars[2 * i + 1]});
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
            const CoordinateSystem system = parseCoordinateSystem(info.coordinateSystem);
            if (!isReadable(system, error))
                return false;
            rasm::PointCloudData sample;
            readSample(*file, scan.web.get(), sample);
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
            scan.coordinateSystem = getSystemName(info.coordinateSystem);
            scan.pointCount = info.pointCount;
            scan.nodes = file->getNodes();
            measureScan(sample, system, scan);
            scan.file = std::move(file);
            return true;
        }

        bool readWebScan(const std::string &url, Scan &scan, const std::atomic<bool> &cancel, std::string &error)
        {
            scan.name = getAddressName(url);
            std::string reason;
            const bool opened = openWebScan(url, scan, cancel, reason);
            if (opened)
                scan.format = "COPC from the web, point format " + std::to_string(scan.file->getInfo().pointFormat);
            const bool ready = opened && readCopc(std::move(scan.file), scan, error);
            // A scan measured from the points that came before the connection failed would look wrong until it is opened again.
            const std::string failure = scan.web->getFailure();
            if (!failure.empty())
                error = "This address could not be opened: " + failure + ".";
            else if (!opened)
                error = "This address could not be opened: " + reason + ". Only a COPC file opens from an address. Download any other LAS or LAZ file, and drop it here.";
            if (!ready || !failure.empty() || cancel)
                return false;
            scan.web->setPatient(scan.closing);
            return true;
        }
    }

    bool openWebScan(const std::string &url, Scan &scan, const std::atomic<bool> &cancel, std::string &reason)
    {
        scan.web = std::make_unique<HttpFile>();
        scan.file = std::make_unique<rasm::CopcFile>();
        if (!scan.web->open(url, cancel, reason))
            return false;
        const auto read = [web = scan.web.get()](uint64_t offset, uint64_t size, char *bytes, std::string &failure)
        {
            return web->read(offset, size, bytes, failure);
        };
        return scan.file->open({.name = getAddressName(url), .size = scan.web->getSize(), .read = read}, reason);
    }

    bool readScan(const std::string &source, Scan &scan, const std::atomic<bool> &cancel, const std::function<void(float)> &sorting, std::string &error)
    {
        if (isWebAddress(source))
            return readWebScan(source, scan, cancel, error);
        // Not through std::filesystem, which throws on Windows for a name that is not UTF-8 (argv's code page).
        scan.name = source.substr(source.find_last_of("/\\") + 1);
        // A COPC file is a LAZ file too: one whose tree is broken is sorted like any other.
        std::unique_ptr<rasm::CopcFile> file = std::make_unique<rasm::CopcFile>();
        std::string reason;
        if (file->open(source, reason))
        {
            scan.format = "COPC, point format " + std::to_string(file->getInfo().pointFormat);
            return readCopc(std::move(file), scan, error);
        }

        // What can be refused is refused before the long work.
        rasm::PointCloudData about;
        if (!rasm::readPointCloudFile(source, about, {.headerOnly = true}))
        {
            error = "This file could not be opened: " + about.error + ".";
            return false;
        }
        if (!isReadable(parseCoordinateSystem(about.coordinateSystem), error))
            return false;
        if (about.pointCount > MAX_SORTED_POINTS)
        {
            error = "This scan has " + std::to_string(about.pointCount / 1000000) + " million points, and a web page can sort " + std::to_string(MAX_SORTED_POINTS / 1000000) +
                    " million. The desktop app opens a scan of any size, and a COPC file of any size opens here.";
            return false;
        }
        scan.format = std::string(about.compressed ? "LAZ" : "LAS") + " 1." + std::to_string(about.versionMinor) + ", point format " + std::to_string(about.pointFormat);
        const std::string sorted = getSortedPath(source);
        if (sorted.empty())
        {
            error = "This file could not be opened: there is no folder for its sorted copy.";
            return false;
        }
        if (!file->open(sorted, reason))
        {
            trimSortedFiles(about.pointCount * SORTING_BYTES);
            sorting(0.0f);
            const bool written = rasm::writeCopcFile({.source = source, .target = sorted, .memoryBudget = SORTING_MEMORY, .progress = sorting, .cancel = &cancel}, reason);
            // Another viewer may have written the same copy meanwhile; Windows does not replace a file that is open.
            std::string openError;
            if (!file->open(sorted, openError))
            {
                error = "This file could not be opened: " + (written ? openError : reason) + ".";
                return false;
            }
        }
        touchSortedFile(sorted);
        trimSortedFiles(0);
        return readCopc(std::move(file), scan, error);
    }

    bool readNodePoints(const Scan &scan, uint32_t node, NodePoints &points)
    {
        rasm::PointCloudData cloud;
        const bool more = scan.hasIntensities || scan.hasClasses;
        if (!scan.file->readNode(node, more ? SCALARS : rasm::PointCloudLoadOptions{.scalar = rasm::PointCloudScalar::NONE}, cloud))
            return false;
        const auto count = static_cast<uint32_t>(cloud.positions.size());
        const rasm::PointCloudNode &record = scan.nodes[node];
        points.positions.resize(count);
        points.scalarCount = more ? 3 : 1;
        points.scalars.resize(static_cast<size_t>(count) * points.scalarCount);
        points.classes.reset();
        for (uint32_t i = 0; i < count; ++i)
        {
            points.positions[i] = glm::vec3(cloud.positions[i] - record.center);
            float *scalars = &points.scalars[static_cast<size_t>(i) * points.scalarCount];
            scalars[HEIGHT_SCALAR] = static_cast<float>(getHeight(scan, cloud.positions[i]));
            if (!more)
                continue;
            scalars[INTENSITY_SCALAR] = cloud.scalars[2 * static_cast<size_t>(i)];
            scalars[CLASS_SCALAR] = cloud.scalars[2 * static_cast<size_t>(i) + 1];
            points.classes.set(static_cast<size_t>(scalars[CLASS_SCALAR]));
        }
        points.colors.clear();
        if (scan.hasColors)
            points.colors = std::move(cloud.colors);
        // Never sparser than its parent, whose points lie twice as far apart: a few points at the edge are no surface.
        const float parentSpacing = 2.0f * record.spacing;
        const float measured = rasm::measurePointSpacing(points.positions.data(), count);
        points.spacing = measured > 0.0f ? std::min(measured, parentSpacing) : parentSpacing;
        return true;
    }

    bool buildChunks(const NodePoints &points, std::vector<rasm::MeshBuild> &chunks)
    {
        chunks.clear();
        const auto count = static_cast<uint32_t>(points.positions.size());
        for (uint32_t first = 0; first < count; first += rasm::MAX_POINT_CHUNK_POINTS)
        {
            chunks.push_back(rasm::buildPointCloudChunk({.positions = points.positions.data() + first,
                                                         .colors = points.colors.empty() ? nullptr : points.colors.data() + first,
                                                         .scalars = points.scalars.data() + static_cast<size_t>(first) * points.scalarCount,
                                                         .count = std::min(count - first, rasm::MAX_POINT_CHUNK_POINTS),
                                                         .spacing = points.spacing,
                                                         .scalarCount = points.scalarCount}));
            if (!chunks.back().isValid()) // points too far away to be offsets from the node
            {
                chunks.clear();
                return false;
            }
        }
        return true;
    }
}
