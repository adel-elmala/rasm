#include "scan.h"
#include "sortedFiles.h"

#include "rasm/copcWriter.h"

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
        // The disk space that sorting a point takes, in the temporary file and the copy.
        constexpr uint64_t SORTING_BYTES = 70;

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

        // What the view needs to know, measured from an even part of the points.
        void measureScan(const rasm::PointCloudData &cloud, bool geocentric, Scan &scan)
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
            for (const glm::dvec3 &position : cloud.positions)
                values.push_back(getHeight(scan, position));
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
                    if (!file.readNode(static_cast<uint32_t>(n), rasm::PointCloudScalar::NONE, node))
                    {
                        if (web != nullptr && !web->getFailure().empty())
                            return;
                        continue; // the rest may be fine
                    }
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
            measureScan(sample, kind == SystemKind::GEOCENTRIC, scan);
            scan.file = std::move(file);
            return true;
        }
    }

    namespace
    {
        bool readWebScan(const std::string &url, Scan &scan, ReadState &state, std::string &error)
        {
            scan.name = getAddressName(url);
            scan.web = std::make_unique<HttpFile>();
            std::string reason;
            scan.web->open(url, state.cancel, reason);
            std::unique_ptr<rasm::CopcFile> file = std::make_unique<rasm::CopcFile>();
            const auto read = [web = scan.web.get()](uint64_t offset, uint64_t size, char *bytes, std::string &failure)
            {
                return web->read(offset, size, bytes, failure);
            };
            const bool opened = scan.web->getFailure().empty() && file->open({.name = scan.name, .size = scan.web->getSize(), .read = read}, reason);
            if (opened)
                scan.format = "COPC from the web, point format " + std::to_string(file->getInfo().pointFormat);
            const bool ready = opened && readCopc(std::move(file), scan, error);
            // A scan measured from the points that came before the connection failed would look wrong until it is opened again.
            const std::string failure = scan.web->getFailure();
            if (!failure.empty())
                error = "This address could not be opened: " + failure + ".";
            else if (!opened)
                error = "This address could not be opened: " + reason + ". Only a COPC file opens from an address. Download any other LAS or LAZ file, and drop it here.";
            if (!ready || !failure.empty() || state.cancel)
                return false;
            scan.web->setPatient(scan.closing);
            return true;
        }
    }

    bool readScan(rasm::Engine &engine, const std::string &path, Scan &scan, ReadState &state, std::string &error)
    {
        scan.path = path;
        if (isWebAddress(path))
            return readWebScan(path, scan, state, error);
        // Not through std::filesystem, which throws on Windows for a name that is not UTF-8 (argv's code page).
        scan.name = path.substr(path.find_last_of("/\\") + 1);
        // A COPC file is a LAZ file too: one whose tree is broken is sorted like any other.
        const std::string source = engine.resolveAssetPath(path);
        std::unique_ptr<rasm::CopcFile> file = std::make_unique<rasm::CopcFile>();
        std::string reason;
        if (file->open(source, reason))
        {
            scan.format = "COPC, point format " + std::to_string(file->getInfo().pointFormat);
            return readCopc(std::move(file), scan, error);
        }

        // What can be refused is refused before the long work.
        rasm::PointCloudData about;
        SystemKind kind = SystemKind::PROJECTED;
        if (!engine.loadPointCloud(path, about, {.headerOnly = true}))
        {
            error = "This file could not be opened: " + about.error + ".";
            return false;
        }
        if (!isReadable(about.coordinateSystem, kind, error))
            return false;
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
            state.sorting = true;
            const bool written = rasm::writeCopcFile({.source = source, .target = sorted, .progress = &state.progress, .cancel = &state.cancel}, reason);
            state.sorting = false;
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

    bool buildNode(const Scan &scan, uint32_t node, std::vector<rasm::MeshBuild> &chunks)
    {
        chunks.clear();
        rasm::PointCloudData cloud;
        if (!scan.file->readNode(node, rasm::PointCloudScalar::NONE, cloud))
            return false;
        const auto count = static_cast<uint32_t>(cloud.positions.size());
        const rasm::PointCloudNode &record = scan.file->getNodes()[node];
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
        state.cancel = true;
        if (thread.joinable())
            thread.join();
    }

    void ScanReader::open(const std::string &file)
    {
        // The one that is being read already goes on, unless it is about to stop.
        if (file.empty() || (file == getPath() && !(nextPath.empty() && state.cancel)))
            return;
        if (path.empty())
            start(file);
        else
        {
            nextPath = file;
            state.cancel = true;
        }
    }

    void ScanReader::cancel()
    {
        nextPath.clear();
        state.cancel = true;
    }

    const std::string &ScanReader::getPath() const
    {
        return nextPath.empty() ? path : nextPath;
    }

    const ReadState &ScanReader::getState() const
    {
        return state;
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
        if (state.cancel && !result)
            return false;
        scan = std::move(result);
        error = std::move(resultError);
        return true;
    }

    void ScanReader::start(const std::string &file)
    {
        path = file;
        done = false;
        state.sorting = false;
        state.progress = 0.0f;
        state.cancel = false;
        result.reset();
        resultError.clear();
        thread = std::thread([this]()
                             {
                                 rasm::lowerThreadPriority();
                                 // A scan can ask for more memory than there is.
                                 try
                                 {
                                     std::unique_ptr<Scan> scan = std::make_unique<Scan>();
                                     if (readScan(engine, path, *scan, state, resultError))
                                         result = std::move(scan);
                                 }
                                 catch (const std::exception &)
                                 {
                                     resultError = "This scan does not fit in this computer's memory.";
                                 }
                                 done = true; });
    }
}
