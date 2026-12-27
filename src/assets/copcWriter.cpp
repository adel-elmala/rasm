#include "rasm/copcWriter.h"
#include "assets/lasFormat.h"
#include "assets/lazChunkTable.h"
#include "platform/paths.h"
#include "rasm/threadPriority.h"
#include "scene/pointCloudInternal.h"

#include "glm/glm.hpp"
#include "laszip/laszip_api.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace rasm
{
    namespace
    {
        // A point in the temporary file: every field of formats 6 to 8.
        struct PointRecord
        {
            int32_t position[3] = {}; // steps of the file's scale from its offset
            uint16_t intensity = 0;
            uint8_t returns = 0; // the return's number, and how many there are in the high 4 bits
            uint8_t flags = 0;   // the class flags, then the channel, the scan's direction and the edge: format 6's byte 15
            uint8_t classification = 0;
            uint8_t userData = 0;
            int16_t scanAngle = 0; // steps of 0.006 degrees
            uint16_t source = 0;
            uint16_t padding = 0;
            double gpsTime = 0.0;
            uint16_t rgb[4] = {}; // the last is near infrared
        };
        static_assert(sizeof(PointRecord) == 40);

        // Points one after the other in the temporary file.
        struct Extent
        {
            uint64_t first = 0;
            uint64_t count = 0;
        };

        // The points of one cell of the octree, in the temporary file.
        struct CellPoints
        {
            uint32_t level = 0;
            uint64_t code = 0; // the cell's Morton code among the cells of its level
            uint64_t count = 0;
            bool children = false; // it has nodes below it
            std::vector<Extent> extents;
        };

        // What one job reads of the source: points, or whole chunks of a layered LAZ file.
        struct SourcePart
        {
            uint64_t first = 0;
            uint64_t count = 0;
        };

        // Points on their way to a bucket.
        struct BucketBuffer
        {
            std::mutex mutex;
            std::vector<PointRecord> points;
            uint64_t count = 0; // of all the bucket's points so far
        };

        struct Entry
        {
            uint32_t level = 0;
            uint64_t code = 0;
            uint64_t offset = 0;
            uint32_t bytes = 0;
            uint32_t points = 0;
        };

        // The number of points in each cell of a grid, and a value for each once the cells are shared out.
        struct Grid
        {
            uint32_t levels = 0;
            std::vector<std::vector<uint32_t>> counts; // by level, the finest last, in Morton order
            std::vector<uint32_t> buckets;             // of each finest cell
        };

        // A node keeps a point of each of its 128^3 cells, however many that are: the file promises this spacing at every level,
        // and a coarser sample would leave a node nothing once its parent took its own.
        constexpr uint32_t CELLS_LOG = 7;
        constexpr uint32_t ALL_CELLS = 1u << 3 * CELLS_LOG;
        constexpr uint32_t LEAF_POINTS = 16384;        // a node with no more points left keeps them all
        constexpr uint32_t MAX_LEVEL = 19;             // CopcFile's
        constexpr uint64_t MAX_LEAF_POINTS = 1u << 22; // CopcFile's
        constexpr uint32_t GRID_LEVELS = 8;
        constexpr uint64_t POINTS_PER_READ = 250000;
        constexpr size_t SOURCE_BUFFER = 256 << 10;
        constexpr uint64_t MIN_BUCKET_POINTS = 4 * LEAF_POINTS;
        // A bucket's record, its two sorted points, and the copy that a node's compression makes.
        constexpr uint64_t BYTES_PER_BUCKET_POINT = 100;
        // A write to a bucket, in points, and the part of the memory budget that waits for one.
        constexpr uint64_t MIN_WRITE_POINTS = 1024;
        constexpr uint64_t MAX_WRITE_POINTS = 65536;
        constexpr uint64_t BUFFERS_PART = 4;
        constexpr uint32_t VARIABLE_CHUNKS = 0xFFFFFFFFu; // each chunk has a number of points of its own
        constexpr size_t COPC_INFO = LAS_HEADER_14 + LAS_VLR_HEADER;
        constexpr size_t COPC_INFO_BYTES = 160;
        constexpr size_t COPC_ENTRY_BYTES = 32;
        constexpr size_t EVLR_HEADER_BYTES = 60;
        // LASzip's record, in bytes from its start: the compressor and the points per chunk.
        constexpr size_t LASZIP_COMPRESSOR = LAS_VLR_HEADER;
        constexpr size_t LASZIP_CHUNK_SIZE = LAS_VLR_HEADER + 12;

        // Reads points from any place of the source. One for each thread.
        class SourceReader
        {
        public:
            SourceReader() = default;
            ~SourceReader();
            SourceReader(const SourceReader &) = delete;
            SourceReader &operator=(const SourceReader &) = delete;
            bool read(const std::string &path, const LasPointLayout &layout, const SourcePart &part, std::vector<PointRecord> &points, std::string &error);
            // The points of one chunk, added to the others.
            bool readChunk(const std::string &path, const LasHeader &header, const LasRecords &records, const LasPointLayout &layout, const LazChunkPlace &chunk, std::vector<PointRecord> &points,
                           std::string &error);

        private:
            // LASzip reads a few bytes at a time, and in a web page every read of a file goes through the browser.
            std::vector<char> buffer = std::vector<char>(SOURCE_BUFFER);
            std::ifstream file;
            laszip_POINTER reader = nullptr;
            laszip_point *point = nullptr;
            uint64_t next = 0; // the point it reads without a seek
        };

        class CopcWriter
        {
        public:
            CopcWriter(const CopcWriteDesc &desc, std::string &error);
            ~CopcWriter();
            CopcWriter(const CopcWriter &) = delete;
            CopcWriter &operator=(const CopcWriter &) = delete;
            bool write();

        private:
            bool fail(const std::string &reason);
            bool isStopped();
            void addProgress(uint64_t points);
            bool runJobs(size_t count, uint32_t workers, const std::function<bool(uint32_t worker, size_t job)> &job);

            bool openSource();
            bool shareSource(std::ifstream &file);
            uint64_t getCode(const PointRecord &point) const;
            void setCube(const glm::ivec3 &low, const glm::ivec3 &high);
            size_t getPartCount(const CellPoints *cell) const;
            bool readPart(const CellPoints *cell, uint32_t worker, size_t part, std::vector<PointRecord> &points);
            bool readCell(const CellPoints &cell, std::vector<PointRecord> &points);
            bool appendToCell(const std::vector<PointRecord> &points, CellPoints &cell);
            bool countCells(const CellPoints *cell, Grid &grid);
            bool measure(Grid &grid);
            void shareCells(const CellPoints &parent, Grid &grid, uint32_t gridLevel, uint64_t cell, std::vector<CellPoints> &buckets);
            bool split(const CellPoints *cell, Grid &grid, std::vector<CellPoints> &buckets);
            bool buildBucket(const CellPoints &bucket);
            bool buildNode(const std::vector<PointRecord> &records, std::vector<SortedPoint> &points, uint32_t begin, uint32_t end, uint32_t level, uint64_t code, CellPoints *top);
            bool mergeLevel(uint32_t level);
            bool writeNode(uint32_t level, uint64_t code, std::vector<PointRecord> &points, bool children);
            bool compress(const std::vector<PointRecord> &points, std::string &bytes, size_t &chunkBegin, size_t &chunkEnd);
            bool startOutput();
            bool finishOutput();

            const CopcWriteDesc &desc;
            std::string &error;
            std::mutex mutex;          // what the jobs share: error, bounds, tops, the output and its counts
            std::mutex temporaryMutex; // temporary, its end and the cells' extents
            std::atomic<bool> stopped = false;
            std::atomic<uint64_t> done = 0;

            LasHeader header;
            LasPointLayout layout;
            LasRecords records;
            std::string sourceHead;                  // the file's first bytes
            std::vector<LazChunkPlace> sourceChunks; // of a layered file
            std::vector<SourcePart> sourceParts;
            uint32_t threadCount = 1;
            uint32_t sourceThreads = 1;
            uint64_t maxBucketPoints = 0;
            std::vector<std::unique_ptr<SourceReader>> readers;

            glm::ivec3 low = glm::ivec3(0);
            glm::ivec3 high = glm::ivec3(0);
            double gpsLow = 0.0;
            double gpsHigh = 0.0;
            glm::dvec3 cubeLow = glm::dvec3(0.0);
            double cubeSize = 1.0;

            std::filesystem::path temporaryPath;
            std::filesystem::path outputPath;
            std::ofstream temporary;
            uint64_t temporaryEnd = 0; // in points
            std::vector<CellPoints> tops[MAX_LEVEL + 1];

            std::ofstream output;
            uint64_t outputEnd = 0;
            uint64_t pointsStart = 0;
            uint32_t format = 6; // of the output
            uint32_t recordLength = 30;
            std::vector<Entry> entries; // in the order of the file
            uint64_t returnCounts[15] = {};
        };
    }

    namespace
    {
        void put(std::string &bytes, size_t at, const void *value, size_t size)
        {
            std::memcpy(bytes.data() + at, value, size);
        }

        void putU16(std::string &bytes, size_t at, uint16_t value) { put(bytes, at, &value, sizeof(value)); }
        void putU32(std::string &bytes, size_t at, uint32_t value) { put(bytes, at, &value, sizeof(value)); }
        void putU64(std::string &bytes, size_t at, uint64_t value) { put(bytes, at, &value, sizeof(value)); }
        void putF64(std::string &bytes, size_t at, double value) { put(bytes, at, &value, sizeof(value)); }

        // A variable length record's header: the user, the id and the content's length.
        std::string makeRecordHeader(const char *user, uint16_t id, uint16_t length)
        {
            std::string bytes(LAS_VLR_HEADER, '\0');
            put(bytes, 2, user, std::strlen(user));
            putU16(bytes, 18, id);
            putU16(bytes, 20, length);
            return bytes;
        }

        std::string makeExtendedRecordHeader(const char *user, uint16_t id, uint64_t length)
        {
            std::string bytes(EVLR_HEADER_BYTES, '\0');
            put(bytes, 2, user, std::strlen(user));
            putU16(bytes, 18, id);
            putU64(bytes, 20, length);
            return bytes;
        }

        std::string getLaszipError(laszip_POINTER laszip)
        {
            laszip_CHAR *message = nullptr;
            laszip_get_error(laszip, &message);
            return "LASzip: " + std::string(message != nullptr ? message : "no message");
        }

        bool isBefore(const SortedPoint &a, const SortedPoint &b)
        {
            return a.code != b.code ? a.code < b.code : a.index < b.index;
        }

        // The order a scanner made them in, which compresses best. The positions make it the same in every run. A time that is
        // not a number has no order: it comes first.
        bool isRecordBefore(const PointRecord &a, const PointRecord &b)
        {
            const double timeA = std::isnan(a.gpsTime) ? std::numeric_limits<double>::lowest() : a.gpsTime;
            const double timeB = std::isnan(b.gpsTime) ? std::numeric_limits<double>::lowest() : b.gpsTime;
            return std::tie(timeA, a.position[0], a.position[1], a.position[2]) < std::tie(timeB, b.position[0], b.position[1], b.position[2]);
        }

        bool isCellBefore(const CellPoints &a, const CellPoints &b)
        {
            return a.code < b.code;
        }

        PointRecord makeRecord(const laszip_point &point, const LasPointLayout &layout)
        {
            PointRecord record = {.position = {point.X, point.Y, point.Z}, .intensity = point.intensity, .userData = point.user_data, .source = point.point_source_ID};
            const uint32_t scan = static_cast<uint32_t>(point.scan_direction_flag) << 6 | static_cast<uint32_t>(point.edge_of_flight_line) << 7;
            if (layout.extended)
            {
                record.returns = static_cast<uint8_t>(point.extended_return_number | point.extended_number_of_returns << 4);
                record.flags = static_cast<uint8_t>(point.extended_classification_flags | static_cast<uint32_t>(point.extended_scanner_channel) << 4 | scan);
                record.classification = point.extended_classification;
                record.scanAngle = point.extended_scan_angle;
            }
            else
            {
                record.returns = static_cast<uint8_t>(point.return_number | point.number_of_returns << 4);
                record.flags = static_cast<uint8_t>(point.synthetic_flag | static_cast<uint32_t>(point.keypoint_flag) << 1 | static_cast<uint32_t>(point.withheld_flag) << 2 | scan);
                record.classification = point.classification;
                record.scanAngle = static_cast<int16_t>(std::lround(point.scan_angle_rank / 0.006));
            }
            record.gpsTime = layout.gpsTime >= 0 ? point.gps_time : 0.0;
            if (layout.rgb >= 0)
                std::memcpy(record.rgb, point.rgb, sizeof(record.rgb));
            return record;
        }

        void setPoint(laszip_point &point, const PointRecord &record)
        {
            point.X = record.position[0];
            point.Y = record.position[1];
            point.Z = record.position[2];
            point.intensity = record.intensity;
            point.extended_point_type = 1;
            point.extended_return_number = record.returns & 0xFu;
            point.extended_number_of_returns = record.returns >> 4;
            point.extended_classification_flags = record.flags & 0xFu;
            point.extended_scanner_channel = record.flags >> 4 & 3u;
            // LASzip wants these in both forms.
            point.synthetic_flag = record.flags & 1u;
            point.keypoint_flag = record.flags >> 1 & 1u;
            point.withheld_flag = record.flags >> 2 & 1u;
            point.scan_direction_flag = record.flags >> 6 & 1u;
            point.edge_of_flight_line = record.flags >> 7 & 1u;
            point.extended_classification = record.classification;
            point.extended_scan_angle = record.scanAngle;
            point.user_data = record.userData;
            point.point_source_ID = record.source;
            point.gps_time = record.gpsTime;
            std::memcpy(point.rgb, record.rgb, sizeof(record.rgb));
        }

        // LASzip writes its warnings to the terminal, and on a Mac one says for each large table that no memory is free. Errors
        // come back. The level is one for the whole program.
        void silenceLaszip()
        {
            laszip_POINTER laszip = nullptr;
            if (laszip_create(&laszip) != 0)
                return;
            laszip_set_las_message_log_level(laszip, LAS_ERROR);
            laszip_destroy(laszip);
        }

        SourceReader::~SourceReader()
        {
            if (reader == nullptr)
                return;
            laszip_close_reader(reader);
            laszip_destroy(reader);
        }

        bool SourceReader::read(const std::string &path, const LasPointLayout &layout, const SourcePart &part, std::vector<PointRecord> &points, std::string &error)
        {
            bool read = true;
            if (reader == nullptr)
            {
                file.rdbuf()->pubsetbuf(buffer.data(), static_cast<std::streamsize>(buffer.size()));
                file.open(pathFromUtf8(path), std::ios::binary);
                laszip_BOOL compressed = 0;
                if (!file || laszip_create(&reader) != 0)
                {
                    error = "it cannot be read";
                    return false;
                }
                read = laszip_open_reader_stream(reader, file, &compressed) == 0 && laszip_get_point_pointer(reader, &point) == 0;
            }
            // In order it needs no seek, which would go where the file's chunk table says.
            read = read && (part.first == next || laszip_seek_point(reader, static_cast<laszip_I64>(part.first)) == 0);
            next = part.first + part.count;
            points.resize(read ? static_cast<size_t>(part.count) : 0);
            for (uint64_t i = 0; read && i < part.count; ++i)
            {
                read = laszip_read_point(reader) == 0;
                points[i] = makeRecord(*point, layout);
            }
            if (!read)
                error = getLaszipError(reader);
            return read;
        }

        bool SourceReader::readChunk(const std::string &path, const LasHeader &header, const LasRecords &records, const LasPointLayout &layout, const LazChunkPlace &chunk,
                                     std::vector<PointRecord> &points, std::string &error)
        {
            if (!file.is_open())
                file.open(pathFromUtf8(path), std::ios::binary);
            std::string laz;
            if (!readLazChunk(file, header, records.laszip, chunk, laz, error))
                return false;
            std::istringstream stream(std::move(laz), std::ios::binary);
            laszip_POINTER chunkReader = nullptr;
            laszip_point *chunkPoint = nullptr;
            laszip_BOOL compressed = 0;
            if (laszip_create(&chunkReader) != 0)
            {
                error = "LASzip could not start";
                return false;
            }
            bool read = laszip_open_reader_stream(chunkReader, stream, &compressed) == 0 && laszip_get_point_pointer(chunkReader, &chunkPoint) == 0;
            points.reserve(points.size() + chunk.points);
            for (uint32_t i = 0; read && i < chunk.points; ++i)
            {
                read = laszip_read_point(chunkReader) == 0;
                points.push_back(makeRecord(*chunkPoint, layout));
            }
            if (!read)
                error = getLaszipError(chunkReader);
            laszip_close_reader(chunkReader);
            laszip_destroy(chunkReader);
            return read;
        }
    }

    // How it works (Potree's converter does the same; Schütz, Ohrhallinger and Wimmer 2020). It counts the points in a grid of
    // cells, and joins cells into buckets that fit in memory. It writes the points to a temporary file, each bucket's in as few
    // pieces as memory allows. Then it sorts each bucket into the nodes below the bucket's cell. Those cells' own nodes, and the
    // nodes above them, are samples of the points below, so they come last, from the deepest level up. A point is in one node only.
    namespace
    {
        CopcWriter::CopcWriter(const CopcWriteDesc &desc, std::string &error) : desc(desc), error(error)
        {
        }

        CopcWriter::~CopcWriter()
        {
            output.close();
            temporary.close();
            std::error_code ignored;
            if (!temporaryPath.empty())
                std::filesystem::remove(temporaryPath, ignored);
            if (!outputPath.empty())
                std::filesystem::remove(outputPath, ignored);
        }

        // The first reason stays. False, for the caller to return.
        bool CopcWriter::fail(const std::string &reason)
        {
            const std::lock_guard<std::mutex> lock(mutex);
            if (!stopped.exchange(true))
                error = reason;
            return false;
        }

        bool CopcWriter::isStopped()
        {
            if (!stopped && desc.cancel != nullptr && *desc.cancel)
                fail("it was cancelled");
            return stopped;
        }

        // Counting, writing to the buckets, and sorting with compression, which takes the longest.
        void CopcWriter::addProgress(uint64_t points)
        {
            const uint64_t total = 5 * header.pointCount;
            const uint64_t now = done.fetch_add(points) + points;
            if (desc.progress)
                desc.progress(std::min(1.0f, static_cast<float>(static_cast<double>(now) / static_cast<double>(total))));
        }

        // Runs the jobs on up to workers threads, the caller's among them.
        bool CopcWriter::runJobs(size_t count, uint32_t workers, const std::function<bool(uint32_t worker, size_t job)> &job)
        {
            std::atomic<size_t> next = 0;
            const auto work = [this, &next, count, &job](uint32_t worker)
            {
                try
                {
                    for (size_t j = next++; j < count && !isStopped() && job(worker, j);)
                        j = next++;
                }
                catch (const std::exception &)
                {
                    fail("there is not enough memory");
                }
            };
            std::vector<std::thread> threads;
            try
            {
                for (uint32_t w = 1; w < workers && w < count; ++w)
                    threads.emplace_back([&work, w]()
                                         {
                                             lowerThreadPriority();
                                             work(w); });
            }
            catch (const std::exception &)
            {
                // The system gives no more threads: the ones there are do the work.
            }
            work(0);
            for (std::thread &thread : threads)
                thread.join();
            return !stopped;
        }

        bool CopcWriter::openSource()
        {
            std::ifstream file;
            std::string reason;
            if (!openLasFile(desc.source, file, header, records, reason))
                return fail(reason);
            if (header.pointCount == 0)
                return fail("it has no points");
            sourceHead.resize(LAS_HEADER_10);
            file.read(sourceHead.data(), static_cast<std::streamsize>(sourceHead.size()));
            getLasPointLayout(header.format, layout);
            if (layout.rgb >= 0)
                format = header.format == 8 || header.format == 10 ? 8 : 7;
            recordLength = format == 6 ? 30 : format == 7 ? 36
                                                          : 38;

            threadCount = desc.threads != 0 ? desc.threads : std::max(1u, std::thread::hardware_concurrency());
            static std::once_flag silenced;
            std::call_once(silenced, silenceLaszip);
            if (!shareSource(file))
                return false;
            maxBucketPoints = std::clamp(desc.memoryBudget / threadCount / BYTES_PER_BUCKET_POINT, MIN_BUCKET_POINTS, MAX_LEAF_POINTS);
            readers.resize(threadCount);
            for (std::unique_ptr<SourceReader> &reader : readers)
                reader = std::make_unique<SourceReader>();

            // Names of its own: another program may be sorting the same file.
            std::random_device random;
            const std::string name = desc.target + "." + std::to_string(random());
            outputPath = pathFromUtf8(name + ".part");
            temporaryPath = pathFromUtf8(name + ".points");
            // The samples between the levels and a second split of a full cell take some more.
            const uint64_t needed = header.pointCount * (sizeof(PointRecord) + recordLength / 2);
            std::error_code unknown;
            const std::filesystem::path folder = outputPath.parent_path();
            const std::filesystem::space_info space = std::filesystem::space(folder.empty() ? std::filesystem::path(".") : folder, unknown);
            if (!unknown && space.available < needed)
                return fail("sorting it needs about " + std::to_string(needed / 1000000000 + 1) + " GB of free disk space");
            temporary.open(temporaryPath, std::ios::binary | std::ios::trunc);
            if (!temporary)
                return fail("the folder for the sorted file cannot be written to");
            return true;
        }

        // What each job reads. Whole chunks: LASzip starts one at its first point.
        bool CopcWriter::shareSource(std::ifstream &file)
        {
            sourceThreads = threadCount;
            uint64_t partPoints = POINTS_PER_READ;
            const uint32_t chunkPoints = header.compressed && !records.laszip.empty() ? getLazChunkPoints(records.laszip) : 0;
            if (header.compressed && isLazLayered(records.laszip))
            {
                std::string reason;
                if (!findLazChunks(file, header, records.laszip, desc.cancel, sourceChunks, reason))
                    return fail(reason);
            }
            if (chunkPoints > MAX_LEAF_POINTS)
                sourceChunks.clear(); // too large to hold a whole one for each thread
            if (!sourceChunks.empty())
            {
                uint64_t points = 0;
                for (size_t c = 0; c < sourceChunks.size(); ++c)
                {
                    if (sourceChunks[c].points > MAX_LEAF_POINTS)
                        return fail("it has a chunk of " + std::to_string(sourceChunks[c].points) + " points, too many to read");
                    if (points == 0)
                        sourceParts.push_back({.first = c});
                    ++sourceParts.back().count;
                    points += sourceChunks[c].points;
                    if (points >= POINTS_PER_READ)
                        points = 0;
                }
                return true;
            }
            if (header.compressed)
            {
                // Files without chunks, which are old, and files with very large ones are read from the front by one thread.
                const uint32_t compressor = records.laszip.empty() ? 1u : readU16(records.laszip.data() + LASZIP_COMPRESSOR);
                if (compressor >= 2 && chunkPoints == 0)
                    return fail("it is compressed in chunks of changing sizes, which is not supported for its point format");
                if (compressor < 2 || chunkPoints > 4 * POINTS_PER_READ)
                    sourceThreads = 1;
                else
                    partPoints = (POINTS_PER_READ + chunkPoints - 1) / chunkPoints * chunkPoints;
            }
            for (uint64_t first = 0; first < header.pointCount; first += partPoints)
                sourceParts.push_back({.first = first, .count = std::min(partPoints, header.pointCount - first)});
            return true;
        }

        void CopcWriter::setCube(const glm::ivec3 &from, const glm::ivec3 &to)
        {
            const glm::dvec3 a = glm::dvec3(from) * header.scale + header.offset;
            const glm::dvec3 b = glm::dvec3(to) * header.scale + header.offset;
            const glm::dvec3 size = glm::abs(b - a);
            cubeLow = glm::min(a, b);
            cubeSize = std::max({size.x, size.y, size.z});
            if (!(cubeSize > 0.0)) // one place
                cubeSize = 1.0;
        }

        // A point's Morton code in the cube.
        uint64_t CopcWriter::getCode(const PointRecord &point) const
        {
            const glm::dvec3 position = glm::dvec3(point.position[0], point.position[1], point.position[2]) * header.scale + header.offset;
            constexpr double UNITS = 1u << MORTON_LEVELS;
            const glm::dvec3 unit = glm::clamp((position - cubeLow) / cubeSize * UNITS, glm::dvec3(0.0), glm::dvec3(UNITS - 1.0));
            return spreadMortonBits(static_cast<uint32_t>(unit.x)) | spreadMortonBits(static_cast<uint32_t>(unit.y)) << 1 | spreadMortonBits(static_cast<uint32_t>(unit.z)) << 2;
        }

        // The parts that jobs read: the source's, or the cell's extents.
        size_t CopcWriter::getPartCount(const CellPoints *cell) const
        {
            return cell != nullptr ? cell->extents.size() : sourceParts.size();
        }

        // Of the cell, or of the source without one.
        bool CopcWriter::readPart(const CellPoints *cell, uint32_t worker, size_t part, std::vector<PointRecord> &points)
        {
            if (cell != nullptr)
            {
                const Extent extent = cell->extents[part];
                return readCell({.count = extent.count, .extents = {extent}}, points);
            }
            std::string reason;
            const SourcePart &range = sourceParts[part];
            if (sourceChunks.empty())
                return readers[worker]->read(desc.source, layout, range, points, reason) ? true : fail(reason);
            points.clear();
            for (uint64_t c = range.first; c < range.first + range.count; ++c)
            {
                if (isStopped() || !readers[worker]->readChunk(desc.source, header, records, layout, sourceChunks[static_cast<size_t>(c)], points, reason))
                    return fail(reason);
            }
            return true;
        }

        bool CopcWriter::readCell(const CellPoints &cell, std::vector<PointRecord> &points)
        {
            points.resize(static_cast<size_t>(cell.count));
            std::ifstream file(temporaryPath, std::ios::binary);
            size_t at = 0;
            for (const Extent &extent : cell.extents)
            {
                file.seekg(static_cast<std::streamoff>(extent.first * sizeof(PointRecord)));
                file.read(reinterpret_cast<char *>(points.data() + at), static_cast<std::streamsize>(extent.count * sizeof(PointRecord)));
                at += static_cast<size_t>(extent.count);
            }
            return file && at == points.size() ? true : fail("its temporary file cannot be read");
        }

        // Always at the end of the file: a disk writes in order about ten times as fast as to scattered places.
        bool CopcWriter::appendToCell(const std::vector<PointRecord> &points, CellPoints &cell)
        {
            if (points.empty())
                return true;
            bool written = false;
            {
                const std::lock_guard<std::mutex> lock(temporaryMutex);
                temporary.write(reinterpret_cast<const char *>(points.data()), static_cast<std::streamsize>(points.size() * sizeof(PointRecord)));
                temporary.flush();
                written = static_cast<bool>(temporary);
                cell.extents.push_back({.first = temporaryEnd, .count = points.size()});
                temporaryEnd += points.size();
            }
            return written ? true : fail("the disk is full");
        }

        // Counts the points in the grid's finest cells, and the bounds of the source's.
        bool CopcWriter::countCells(const CellPoints *cell, Grid &grid)
        {
            const uint32_t level = cell != nullptr ? cell->level : 0;
            const uint64_t base = cell != nullptr ? cell->code << 3 * grid.levels : 0;
            const uint32_t shift = 3 * (MORTON_LEVELS - level - grid.levels);
            std::vector<std::atomic<uint32_t>> cells(size_t{1} << 3 * grid.levels);
            if (cell == nullptr)
            {
                low = glm::ivec3(std::numeric_limits<int32_t>::max());
                high = glm::ivec3(std::numeric_limits<int32_t>::min());
                gpsLow = std::numeric_limits<double>::max();
                gpsHigh = std::numeric_limits<double>::lowest();
            }
            const auto job = [&](uint32_t worker, size_t j)
            {
                std::vector<PointRecord> points;
                if (!readPart(cell, worker, j, points))
                    return false;
                glm::ivec3 jobLow(std::numeric_limits<int32_t>::max());
                glm::ivec3 jobHigh(std::numeric_limits<int32_t>::min());
                double jobGpsLow = std::numeric_limits<double>::max();
                double jobGpsHigh = std::numeric_limits<double>::lowest();
                for (const PointRecord &point : points)
                {
                    cells[(getCode(point) >> shift) - base].fetch_add(1, std::memory_order_relaxed);
                    const glm::ivec3 position(point.position[0], point.position[1], point.position[2]);
                    jobLow = glm::min(jobLow, position);
                    jobHigh = glm::max(jobHigh, position);
                    jobGpsLow = std::min(jobGpsLow, point.gpsTime);
                    jobGpsHigh = std::max(jobGpsHigh, point.gpsTime);
                }
                if (cell == nullptr)
                {
                    addProgress(points.size());
                    const std::lock_guard<std::mutex> lock(mutex);
                    low = glm::min(low, jobLow);
                    high = glm::max(high, jobHigh);
                    gpsLow = std::min(gpsLow, jobGpsLow);
                    gpsHigh = std::max(gpsHigh, jobGpsHigh);
                }
                return true;
            };
            if (!runJobs(getPartCount(cell), cell != nullptr ? threadCount : sourceThreads, job))
                return false;
            grid.counts.assign(grid.levels + 1, {});
            grid.counts[grid.levels].assign(cells.begin(), cells.end());
            for (uint32_t g = grid.levels; g-- > 0;)
            {
                grid.counts[g].resize(size_t{1} << 3 * g);
                for (size_t c = 0; c < grid.counts[g + 1].size(); ++c)
                    grid.counts[g][c >> 3] += grid.counts[g + 1][c];
            }
            return true;
        }

        // The cube around the points and their counts in it. The header's bounds are right in most files, and then one read is enough.
        bool CopcWriter::measure(Grid &grid)
        {
            const glm::dvec3 a = glm::round((header.boundsMin - header.offset) / header.scale);
            const glm::dvec3 b = glm::round((header.boundsMax - header.offset) / header.scale);
            constexpr double LIMIT = std::numeric_limits<int32_t>::max();
            glm::ivec3 usedLow(0);
            glm::ivec3 usedHigh(0);
            const glm::dvec3 size = glm::max(glm::abs(a), glm::abs(b));
            if (size.x <= LIMIT && size.y <= LIMIT && size.z <= LIMIT)
            {
                usedLow = glm::ivec3(glm::min(a, b));
                usedHigh = glm::ivec3(glm::max(a, b));
            }
            setCube(usedLow, usedHigh);
            if (!countCells(nullptr, grid))
                return false;
            const double usedSize = cubeSize;
            const bool inside = low.x >= usedLow.x && low.y >= usedLow.y && low.z >= usedLow.z && high.x <= usedHigh.x && high.y <= usedHigh.y && high.z <= usedHigh.z;
            setCube(low, high);
            // The file keeps the distance between a level's points as a float.
            const float spacing = static_cast<float>(cubeSize / (1u << CELLS_LOG));
            if (!std::isfinite(spacing) || !(std::ldexp(spacing, -static_cast<int>(MAX_LEVEL)) > 0.0f) || !std::isfinite(cubeLow.x + cubeLow.y + cubeLow.z))
                return fail("its scale or its offset makes impossible positions");
            if (inside && usedSize <= 1.01 * cubeSize)
            {
                setCube(usedLow, usedHigh);
                return true;
            }
            done = 0;
            return countCells(nullptr, grid);
        }

        // Makes a bucket of the grid's cell when its points fit, or when it is a finest cell, and else of its children.
        void CopcWriter::shareCells(const CellPoints &parent, Grid &grid, uint32_t gridLevel, uint64_t cell, std::vector<CellPoints> &buckets)
        {
            const uint32_t count = grid.counts[gridLevel][cell];
            if (count == 0)
                return;
            if (count > maxBucketPoints && gridLevel < grid.levels)
            {
                for (uint64_t child = 8 * cell; child < 8 * cell + 8; ++child)
                    shareCells(parent, grid, gridLevel + 1, child, buckets);
                return;
            }
            const uint32_t shift = 3 * (grid.levels - gridLevel);
            std::fill(grid.buckets.begin() + static_cast<ptrdiff_t>(cell << shift), grid.buckets.begin() + static_cast<ptrdiff_t>((cell + 1) << shift), static_cast<uint32_t>(buckets.size()));
            buckets.push_back({.level = parent.level + gridLevel, .code = (parent.code << 3 * gridLevel) + cell, .count = count});
        }

        // Writes the cell's points, or the source's, to buckets below it.
        bool CopcWriter::split(const CellPoints *cell, Grid &grid, std::vector<CellPoints> &buckets)
        {
            const CellPoints parent = cell != nullptr ? CellPoints{.level = cell->level, .code = cell->code} : CellPoints{};
            grid.buckets.assign(size_t{1} << 3 * grid.levels, 0);
            shareCells(parent, grid, 0, 0, buckets);
            grid.counts.clear();
            const uint32_t shift = 3 * (MORTON_LEVELS - parent.level - grid.levels);
            const uint64_t base = parent.code << 3 * grid.levels;
            std::vector<BucketBuffer> buffers(buckets.size());
            const uint64_t writePoints = std::clamp(desc.memoryBudget / BUFFERS_PART / sizeof(PointRecord) / buckets.size(), MIN_WRITE_POINTS, MAX_WRITE_POINTS);
            const auto job = [&](uint32_t worker, size_t j)
            {
                std::vector<PointRecord> points;
                if (!readPart(cell, worker, j, points))
                    return false;
                // Bucket after bucket.
                std::vector<uint32_t> bucketOf(points.size());
                std::vector<uint32_t> starts(buckets.size() + 1);
                for (size_t i = 0; i < points.size(); ++i)
                {
                    bucketOf[i] = grid.buckets[(getCode(points[i]) >> shift) - base];
                    ++starts[bucketOf[i] + 1];
                }
                for (size_t b = 0; b < buckets.size(); ++b)
                    starts[b + 1] += starts[b];
                std::vector<PointRecord> grouped(points.size());
                std::vector<uint32_t> next(starts.begin(), starts.end() - 1);
                for (size_t i = 0; i < points.size(); ++i)
                    grouped[next[bucketOf[i]]++] = points[i];
                for (size_t b = 0; b < buckets.size(); ++b)
                {
                    const uint64_t count = starts[b + 1] - starts[b];
                    if (count == 0)
                        continue;
                    BucketBuffer &buffer = buffers[b];
                    const std::lock_guard<std::mutex> lock(buffer.mutex);
                    buffer.count += count;
                    if (buffer.count > buckets[b].count)
                        return fail("it changed while it was read");
                    buffer.points.reserve(writePoints);
                    for (uint32_t i = starts[b]; i < starts[b + 1]; ++i)
                    {
                        buffer.points.push_back(grouped[i]);
                        if (buffer.points.size() < writePoints)
                            continue;
                        if (!appendToCell(buffer.points, buckets[b]))
                            return false;
                        buffer.points.clear();
                    }
                }
                if (cell == nullptr)
                    addProgress(points.size());
                return true;
            };
            const auto writeRest = [&](uint32_t, size_t b)
            {
                const bool written = appendToCell(buffers[b].points, buckets[b]);
                buffers[b].points = {};
                return written;
            };
            return runJobs(getPartCount(cell), cell != nullptr ? threadCount : sourceThreads, job) && runJobs(buckets.size(), threadCount, writeRest);
        }

        // The nodes of the bucket's cell and below. The cell's own node waits in the temporary file: the nodes above take points from it.
        bool CopcWriter::buildBucket(const CellPoints &bucket)
        {
            if (bucket.level >= MAX_LEVEL)
            {
                const std::lock_guard<std::mutex> lock(mutex);
                tops[bucket.level].push_back(bucket);
                return true;
            }
            std::vector<PointRecord> points;
            if (!readCell(bucket, points))
                return false;
            std::vector<SortedPoint> sorted(points.size());
            for (uint32_t i = 0; i < sorted.size(); ++i)
                sorted[i] = {.code = getCode(points[i]), .index = i};
            std::sort(sorted.begin(), sorted.end(), isBefore);
            CellPoints top = {.level = bucket.level, .code = bucket.code};
            if (!buildNode(points, sorted, 0, static_cast<uint32_t>(sorted.size()), bucket.level, bucket.code, &top))
                return false;
            const std::lock_guard<std::mutex> lock(mutex);
            tops[bucket.level].push_back(std::move(top));
            return true;
        }

        // The node of points [begin, end), in Morton order, and those below it.
        bool CopcWriter::buildNode(const std::vector<PointRecord> &points, std::vector<SortedPoint> &sorted, uint32_t begin, uint32_t end, uint32_t level, uint64_t code, CellPoints *top)
        {
            const uint32_t count = end - begin;
            std::vector<PointRecord> own;
            uint32_t restEnd = begin;
            if (count <= LEAF_POINTS || level >= MAX_LEVEL)
            {
                for (uint32_t i = begin; i < end; ++i)
                    own.push_back(points[sorted[i].index]);
            }
            else
            {
                std::vector<SortedPoint> chosen;
                std::vector<SortedPoint> rest;
                samplePointCells(sorted.data() + begin, count, level, CELLS_LOG, ALL_CELLS, chosen, rest);
                std::copy(rest.begin(), rest.end(), sorted.begin() + begin);
                restEnd = begin + static_cast<uint32_t>(rest.size());
                for (const SortedPoint &point : chosen)
                    own.push_back(points[point.index]);
            }
            const uint32_t shift = 3 * (MORTON_LEVELS - level - 1);
            for (uint32_t i = begin; i < restEnd;)
            {
                const uint64_t child = sorted[i].code >> shift;
                uint32_t childEnd = i + 1;
                while (childEnd < restEnd && sorted[childEnd].code >> shift == child)
                    ++childEnd;
                if (!buildNode(points, sorted, i, childEnd, level + 1, child, nullptr))
                    return false;
                i = childEnd;
            }
            if (top == nullptr)
                return writeNode(level, code, own, restEnd > begin);
            top->children = restEnd > begin;
            top->count = own.size();
            return appendToCell(own, *top);
        }

        // The nodes of the level above from the waiting nodes of this one, which are complete then.
        bool CopcWriter::mergeLevel(uint32_t level)
        {
            std::vector<CellPoints> &cells = tops[level];
            std::sort(cells.begin(), cells.end(), isCellBefore);
            std::vector<size_t> families; // the first cell of each
            for (size_t c = 0; c < cells.size(); ++c)
            {
                if (c == 0 || cells[c].code >> 3 != cells[c - 1].code >> 3)
                    families.push_back(c);
            }
            size_t batch = 0; // its first family
            const auto job = [&](uint32_t, size_t j)
            {
                const size_t f = batch + j;
                const size_t firstCell = families[f];
                const size_t endCell = f + 1 < families.size() ? families[f + 1] : cells.size();
                std::vector<PointRecord> points;
                std::vector<SortedPoint> sorted;
                for (size_t c = firstCell; c < endCell; ++c)
                {
                    std::vector<PointRecord> own;
                    if (!readCell(cells[c], own))
                        return false;
                    points.insert(points.end(), own.begin(), own.end());
                }
                for (uint32_t i = 0; i < points.size(); ++i)
                    sorted.push_back({.code = getCode(points[i]), .index = i});
                std::sort(sorted.begin(), sorted.end(), isBefore);
                std::vector<SortedPoint> chosen;
                std::vector<SortedPoint> rest;
                samplePointCells(sorted.data(), static_cast<uint32_t>(sorted.size()), level - 1, CELLS_LOG, ALL_CELLS, chosen, rest);
                size_t next = 0;
                // Too many points in a place that has no smaller cells: a parent's cube holds them too.
                std::vector<PointRecord> above;
                for (size_t c = firstCell; c < endCell; ++c)
                {
                    std::vector<PointRecord> own;
                    for (; next < rest.size() && rest[next].code >> 3 * (MORTON_LEVELS - level) == cells[c].code; ++next)
                        (own.size() < MAX_LEAF_POINTS ? own : above).push_back(points[rest[next].index]);
                    if (!writeNode(level, cells[c].code, own, cells[c].children))
                        return false;
                }
                for (const SortedPoint &point : chosen)
                    above.push_back(points[point.index]);
                CellPoints parent = {.level = level - 1, .code = cells[firstCell].code >> 3, .count = above.size(), .children = true};
                if (!appendToCell(above, parent))
                    return false;
                const std::lock_guard<std::mutex> lock(mutex);
                tops[level - 1].push_back(std::move(parent));
                return true;
            };
            // As many families at once as the memory budget has room for: their samples are large where points fill a volume.
            while (batch < families.size())
            {
                size_t end = batch;
                uint64_t points = 0;
                do
                {
                    const size_t endCell = end + 1 < families.size() ? families[end + 1] : cells.size();
                    for (size_t c = families[end]; c < endCell; ++c)
                        points += cells[c].count;
                    ++end;
                } while (end < families.size() && points < threadCount * maxBucketPoints);
                if (!runJobs(end - batch, threadCount, job))
                    return false;
                batch = end;
            }
            return true;
        }

        // The points as a LAZ file of one chunk: LASzip has no smaller unit. The chunk is [chunkBegin, chunkEnd) of it.
        bool CopcWriter::compress(const std::vector<PointRecord> &points, std::string &bytes, size_t &chunkBegin, size_t &chunkEnd)
        {
            std::ostringstream stream(std::ios::binary);
            laszip_POINTER writer = nullptr;
            laszip_header *laz = nullptr;
            laszip_point *point = nullptr;
            if (laszip_create(&writer) != 0)
                return fail("LASzip could not start");
            bool written = laszip_get_header_pointer(writer, &laz) == 0;
            if (written)
            {
                laz->version_major = 1;
                laz->version_minor = 4;
                laz->header_size = LAS_HEADER_14;
                laz->offset_to_point_data = LAS_HEADER_14;
                laz->point_data_format = static_cast<laszip_U8>(format);
                laz->point_data_record_length = static_cast<laszip_U16>(recordLength);
                laz->extended_number_of_point_records = points.size();
                laz->x_scale_factor = header.scale.x;
                laz->y_scale_factor = header.scale.y;
                laz->z_scale_factor = header.scale.z;
                laz->x_offset = header.offset.x;
                laz->y_offset = header.offset.y;
                laz->z_offset = header.offset.z;
            }
            written = written && laszip_set_chunk_size(writer, 2 * MAX_LEAF_POINTS) == 0 && laszip_open_writer_stream(writer, stream, 1, 0) == 0 && laszip_get_point_pointer(writer, &point) == 0;
            for (size_t i = 0; written && i < points.size(); ++i)
            {
                setPoint(*point, points[i]);
                written = laszip_write_point(writer) == 0;
            }
            written = written && laszip_close_writer(writer) == 0;
            const std::string reason = written ? "" : getLaszipError(writer);
            laszip_destroy(writer);
            if (!written)
                return fail(reason);
            bytes = std::move(stream).str();
            // The place of the chunk table, right after the chunk, comes before it.
            const auto *start = reinterpret_cast<const uint8_t *>(bytes.data());
            chunkBegin = readU32(start + 96) + sizeof(uint64_t);
            chunkEnd = static_cast<size_t>(readU64(start + chunkBegin - sizeof(uint64_t)));
            return true;
        }

        // An empty node is written only to keep the path to the nodes below it.
        bool CopcWriter::writeNode(uint32_t level, uint64_t code, std::vector<PointRecord> &points, bool children)
        {
            if (isStopped())
                return false;
            std::string bytes;
            size_t chunkBegin = 0;
            size_t chunkEnd = 0;
            if (!points.empty())
            {
                std::sort(points.begin(), points.end(), isRecordBefore);
                if (!compress(points, bytes, chunkBegin, chunkEnd))
                    return false;
            }
            else if (!children)
                return true;
            addProgress(3 * points.size());
            bool written = true;
            {
                const std::lock_guard<std::mutex> lock(mutex);
                const auto size = static_cast<uint32_t>(chunkEnd - chunkBegin);
                entries.push_back({.level = level, .code = code, .offset = points.empty() ? 0 : outputEnd, .bytes = size, .points = static_cast<uint32_t>(points.size())});
                output.write(bytes.data() + chunkBegin, static_cast<std::streamsize>(size));
                outputEnd += size;
                for (const PointRecord &point : points)
                {
                    const uint32_t number = point.returns & 0xFu;
                    if (number > 0)
                        ++returnCounts[number - 1];
                }
                written = static_cast<bool>(output);
            }
            return written ? true : fail("the disk is full");
        }

        // The records before the points. The header and COPC's record are filled in at the end.
        bool CopcWriter::startOutput()
        {
            std::string sample;
            size_t chunkBegin = 0;
            size_t chunkEnd = 0;
            if (!compress(std::vector<PointRecord>(1), sample, chunkBegin, chunkEnd))
                return false;
            std::string head(LAS_HEADER_14, '\0');
            head += makeRecordHeader("copc", 1, COPC_INFO_BYTES);
            head.resize(COPC_INFO + COPC_INFO_BYTES, '\0');
            const size_t laszip = head.size();
            head += sample.substr(LAS_HEADER_14, chunkBegin - sizeof(uint64_t) - LAS_HEADER_14);
            putU32(head, laszip + LASZIP_CHUNK_SIZE, VARIABLE_CHUNKS);
            const std::string &wkt = records.coordinateSystem;
            if (!wkt.empty() && wkt.size() < 0xFFFF)
            {
                head += makeRecordHeader("LASF_Projection", 2112, static_cast<uint16_t>(wkt.size() + 1)) + wkt;
                head.push_back('\0');
            }
            head.append(records.geoKeys.begin(), records.geoKeys.end());
            pointsStart = head.size();
            head.append(sizeof(uint64_t), '\0'); // the chunk table's place
            output.open(outputPath, std::ios::binary | std::ios::trunc);
            output.write(head.data(), static_cast<std::streamsize>(head.size()));
            outputEnd = head.size();
            return output ? true : fail("the folder for the sorted file cannot be written to");
        }

        bool CopcWriter::finishOutput()
        {
            const std::string &wkt = records.coordinateSystem;
            const uint64_t tableStart = outputEnd;
            std::vector<LazChunk> chunks;
            std::string hierarchy;
            for (const Entry &entry : entries)
            {
                if (entry.points > 0)
                    chunks.push_back({.points = entry.points, .bytes = entry.bytes});
                const size_t at = hierarchy.size();
                hierarchy.resize(at + COPC_ENTRY_BYTES);
                putU32(hierarchy, at, entry.level);
                putU32(hierarchy, at + 4, compactMortonBits(entry.code));
                putU32(hierarchy, at + 8, compactMortonBits(entry.code >> 1));
                putU32(hierarchy, at + 12, compactMortonBits(entry.code >> 2));
                putU64(hierarchy, at + 16, entry.offset);
                putU32(hierarchy, at + 24, entry.bytes);
                putU32(hierarchy, at + 28, entry.points);
            }
            std::string tail = packLazChunkTable(chunks);
            const uint64_t extended = tableStart + tail.size();
            const uint64_t hierarchyStart = extended + EVLR_HEADER_BYTES;
            tail += makeExtendedRecordHeader("copc", 1000, hierarchy.size()) + hierarchy;
            uint32_t extendedCount = 1;
            if (wkt.size() >= 0xFFFF)
            {
                tail += makeExtendedRecordHeader("LASF_Projection", 2112, wkt.size() + 1) + wkt;
                tail.push_back('\0');
                ++extendedCount;
            }

            // The source's ids and dates, and what is new.
            std::string head(COPC_INFO + COPC_INFO_BYTES, '\0');
            put(head, 0, sourceHead.data(), 94);
            const auto encoding = static_cast<uint16_t>((readU16(reinterpret_cast<const uint8_t *>(sourceHead.data()) + 6) & 0x09u) | (records.geoKeyRecords == 0 || !wkt.empty() ? 0x10u : 0u));
            putU16(head, 6, encoding);
            head[24] = 1;
            head[25] = 4;
            constexpr char SOFTWARE[32] = "RASM";
            put(head, 58, SOFTWARE, sizeof(SOFTWARE));
            putU16(head, 94, static_cast<uint16_t>(LAS_HEADER_14));
            putU32(head, 96, static_cast<uint32_t>(pointsStart));
            putU32(head, 100, 2 + (!wkt.empty() && wkt.size() < 0xFFFF ? 1u : 0u) + records.geoKeyRecords);
            head[104] = static_cast<char>(format | 0x80u);
            putU16(head, 105, static_cast<uint16_t>(recordLength));
            const glm::dvec3 a = glm::dvec3(low) * header.scale + header.offset;
            const glm::dvec3 b = glm::dvec3(high) * header.scale + header.offset;
            for (int axis = 0; axis < 3; ++axis)
            {
                const auto step = static_cast<size_t>(axis);
                putF64(head, 131 + 8 * step, header.scale[axis]);
                putF64(head, 155 + 8 * step, header.offset[axis]);
                putF64(head, 179 + 16 * step, std::max(a[axis], b[axis]));
                putF64(head, 187 + 16 * step, std::min(a[axis], b[axis]));
                putF64(head, COPC_INFO + 8 * step, cubeLow[axis] + 0.5 * cubeSize);
            }
            putU64(head, 235, extended);
            putU32(head, 243, extendedCount);
            putU64(head, 247, header.pointCount);
            put(head, 255, returnCounts, sizeof(returnCounts));
            put(head, LAS_HEADER_14, makeRecordHeader("copc", 1, COPC_INFO_BYTES).data(), LAS_VLR_HEADER);
            putF64(head, COPC_INFO + 24, 0.5 * cubeSize);
            putF64(head, COPC_INFO + 32, cubeSize / (1u << CELLS_LOG));
            putU64(head, COPC_INFO + 40, hierarchyStart);
            putU64(head, COPC_INFO + 48, hierarchy.size());
            putF64(head, COPC_INFO + 56, gpsLow <= gpsHigh ? gpsLow : 0.0); // no time is a number
            putF64(head, COPC_INFO + 64, gpsLow <= gpsHigh ? gpsHigh : 0.0);

            output.write(tail.data(), static_cast<std::streamsize>(tail.size()));
            output.seekp(0);
            output.write(head.data(), static_cast<std::streamsize>(head.size()));
            output.seekp(static_cast<std::streamoff>(pointsStart));
            output.write(reinterpret_cast<const char *>(&tableStart), sizeof(tableStart));
            output.close();
            if (!output)
                return fail("the disk is full");
            std::error_code failed;
            std::filesystem::rename(outputPath, pathFromUtf8(desc.target), failed);
            return failed ? fail("the sorted file cannot be given its name") : true;
        }

        bool CopcWriter::write()
        {
            if (!openSource() || !startOutput())
                return false;
            std::vector<CellPoints> buckets;
            {
                Grid grid = {.levels = header.pointCount <= maxBucketPoints ? 0 : GRID_LEVELS};
                if (!measure(grid) || !split(nullptr, grid, buckets))
                    return false;
            }
            readers.clear();
            // A cell that is still too full, as when one stray point far away makes the cube large, is split again.
            for (size_t b = 0; b < buckets.size();)
            {
                const CellPoints cell = buckets[b];
                if (cell.count <= maxBucketPoints || cell.level >= MAX_LEVEL)
                {
                    ++b;
                    continue;
                }
                Grid grid = {.levels = std::min(GRID_LEVELS, MAX_LEVEL - cell.level)};
                std::vector<CellPoints> parts;
                if (!countCells(&cell, grid) || !split(&cell, grid, parts))
                    return false;
                buckets[b] = buckets.back();
                buckets.pop_back();
                buckets.insert(buckets.end(), parts.begin(), parts.end());
            }
            if (!runJobs(buckets.size(), threadCount, [&](uint32_t, size_t b)
                         { return buildBucket(buckets[b]); }))
                return false;
            for (uint32_t level = MAX_LEVEL; level > 0; --level)
            {
                if (!mergeLevel(level))
                    return false;
            }
            const CellPoints &root = tops[0].at(0);
            if (root.count > MAX_LEAF_POINTS)
                return fail("it has too many points in one place");
            std::vector<PointRecord> points;
            return readCell(root, points) && writeNode(0, 0, points, root.children) && finishOutput();
        }
    }

    bool writeCopcFile(const CopcWriteDesc &desc, std::string &error)
    {
        ZoneScoped;
        error.clear();
        try
        {
            CopcWriter writer(desc, error);
            return writer.write();
        }
        catch (const std::exception &)
        {
            error = "there is not enough memory";
            return false;
        }
    }
}
