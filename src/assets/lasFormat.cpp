#include "assets/lasFormat.h"
#include "assets/geoKeys.h"
#include "platform/paths.h"

#include "laszip/laszip_api.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace rasm
{
    namespace
    {
        constexpr size_t EVLR_HEADER = 60;
        constexpr uint32_t WKT_RECORD = 2112;
        constexpr uint32_t LASZIP_RECORD = 22204;
        constexpr uint32_t COPC_INFO_RECORD = 1;

        // LASzip's record (laszip.hpp), in bytes from its content's start: 6 bytes an item from LASZIP_ITEMS on.
        constexpr size_t LASZIP_CODER = 2;
        constexpr size_t LASZIP_CHUNK_SIZE = 12;
        constexpr size_t LASZIP_ITEM_COUNT = 32;
        constexpr size_t LASZIP_ITEMS = 34;
        constexpr uint16_t LAYERED_CHUNKED = 3;
        constexpr uint32_t VARIABLE_CHUNKS = 0xFFFFFFFFu;
        constexpr uint64_t MAX_CHUNK_BYTES = 0xFFFFFFFFull; // LASzip adds the layers' sizes in 32 bits

        // LASzip counts points in 32 bits when it seeks, and so do the readers here.
        constexpr uint64_t MAX_POINTS = 0xFFFFFFFFull;

        // A part of a point that LASzip compresses on its own: its type, its bytes, and the layers of a chunk it takes.
        struct LaszipItem
        {
            uint16_t type = 0;
            uint16_t size = 0;
            uint32_t layers = 0;
        };
    }

    namespace
    {
        static_assert(std::endian::native == std::endian::little, "the LAS reader reads little-endian fields in place");

        // A record's user id, NUL-padded to 16 bytes.
        bool isUser(const uint8_t *user, const char *name)
        {
            const size_t length = std::strlen(name);
            return std::memcmp(user, name, length) == 0 && (length == 16 || user[length] == 0);
        }

        // The items of a point of formats 6 to 10, in LASzip's order; the last are the extra bytes, a layer each.
        std::vector<LaszipItem> getLayeredItems(const LasHeader &header)
        {
            std::vector<LaszipItem> items = {{.type = 10, .size = 30, .layers = 9}};
            if (header.format == 7)
                items.push_back({.type = 11, .size = 6, .layers = 1});
            if (header.format == 8 || header.format == 10)
                items.push_back({.type = 12, .size = 8, .layers = 2});
            if (header.format >= 9)
                items.push_back({.type = 13, .size = 29, .layers = 1});
            LasPointLayout layout;
            getLasPointLayout(header.format, layout);
            if (header.recordLength > layout.size)
                items.push_back({.type = 14, .size = static_cast<uint16_t>(header.recordLength - layout.size), .layers = header.recordLength - layout.size});
            return items;
        }

        // Of a layered chunk, up to its layers.
        size_t getLazChunkHead(const LasHeader &header)
        {
            size_t layers = 0;
            for (const LaszipItem &item : getLayeredItems(header))
                layers += item.layers;
            return header.recordLength + 4 + 4 * layers;
        }

        // The whole chunk's, from its head.
        uint64_t getLazChunkBytes(const uint8_t *chunk, size_t head, const LasHeader &header)
        {
            uint64_t total = head;
            for (size_t at = header.recordLength + 4; at < head; at += 4)
                total += readU32(chunk + at);
            return total;
        }

        void writeBytes(std::string &bytes, size_t at, const void *value, size_t size)
        {
            std::memcpy(bytes.data() + at, value, size);
        }

        float getScalar(PointCloudScalar scalar, uint16_t intensity, uint32_t classification, double elevation, double gpsTime, uint32_t returnNumber)
        {
            switch (scalar)
            {
            case PointCloudScalar::INTENSITY:
                return static_cast<float>(intensity);
            case PointCloudScalar::CLASSIFICATION:
                return static_cast<float>(classification);
            case PointCloudScalar::ELEVATION:
                return static_cast<float>(elevation);
            case PointCloudScalar::GPS_TIME:
                return static_cast<float>(gpsTime);
            case PointCloudScalar::RETURN_NUMBER:
                return static_cast<float>(returnNumber);
            case PointCloudScalar::NONE:
                break;
            }
            return 0.0f;
        }
    }

    uint16_t readU16(const uint8_t *bytes)
    {
        uint16_t value = 0;
        std::memcpy(&value, bytes, sizeof(value));
        return value;
    }

    uint32_t readU32(const uint8_t *bytes)
    {
        uint32_t value = 0;
        std::memcpy(&value, bytes, sizeof(value));
        return value;
    }

    int32_t readI32(const uint8_t *bytes)
    {
        int32_t value = 0;
        std::memcpy(&value, bytes, sizeof(value));
        return value;
    }

    uint64_t readU64(const uint8_t *bytes)
    {
        uint64_t value = 0;
        std::memcpy(&value, bytes, sizeof(value));
        return value;
    }

    double readF64(const uint8_t *bytes)
    {
        double value = 0.0;
        std::memcpy(&value, bytes, sizeof(value));
        return value;
    }

    glm::dvec3 readDvec3(const uint8_t *bytes, size_t stride)
    {
        return {readF64(bytes), readF64(bytes + stride), readF64(bytes + 2 * stride)};
    }

    bool getLasPointLayout(uint32_t format, LasPointLayout &layout)
    {
        // Sizes of formats 0 to 10 (LAS 1.4 R15, section 2.6).
        constexpr uint32_t SIZES[] = {20, 28, 26, 34, 57, 63, 30, 36, 38, 59, 67};
        constexpr int32_t GPS[] = {-1, 20, -1, 20, 20, 20, 22, 22, 22, 22, 22};
        constexpr int32_t RGB[] = {-1, -1, 20, 28, -1, 28, -1, 30, 30, -1, 30};
        if (format > 10)
            return false;
        layout = {.size = SIZES[format], .gpsTime = GPS[format], .rgb = RGB[format], .extended = format >= 6};
        return true;
    }

    bool parseLasHeader(const uint8_t *bytes, size_t size, LasHeader &header, std::string &error)
    {
        if (size < LAS_HEADER_10 || std::memcmp(bytes, "LASF", 4) != 0)
        {
            error = "it is not a LAS file (no LASF signature)";
            return false;
        }
        if (bytes[24] != 1 || bytes[25] > 4)
        {
            error = "LAS " + std::to_string(bytes[24]) + "." + std::to_string(bytes[25]) + " is not read (1.0 to 1.4 are)";
            return false;
        }
        header.versionMinor = bytes[25];
        header.headerSize = readU16(bytes + 94);
        header.pointOffset = readU32(bytes + 96);
        header.vlrCount = readU32(bytes + 100);
        // LASzip marks a compressed file's format with bit 7 (and bit 6 in early versions).
        header.compressed = (bytes[104] & 0xC0) != 0;
        header.format = bytes[104] & 0x3F;
        header.recordLength = readU16(bytes + 105);
        header.pointCount = readU32(bytes + 107);
        header.scale = readDvec3(bytes + 131, 8);
        header.offset = readDvec3(bytes + 155, 8);
        header.boundsMax = readDvec3(bytes + 179, 16);
        header.boundsMin = readDvec3(bytes + 187, 16);
        if (header.versionMinor >= 4 && header.headerSize >= LAS_HEADER_14 && size >= LAS_HEADER_14)
        {
            header.evlrStart = readU64(bytes + 235);
            header.evlrCount = readU32(bytes + 243);
            // The 64-bit count, which the legacy one (0 for formats 6 to 10) does not replace.
            const uint64_t count = readU64(bytes + 247);
            header.pointCount = header.pointCount != 0 && count == 0 ? header.pointCount : count;
        }
        LasPointLayout layout;
        if (!getLasPointLayout(header.format, layout))
        {
            error = "point format " + std::to_string(header.format) + " is unknown (0 to 10 are)";
            return false;
        }
        if (header.recordLength < layout.size || header.headerSize < LAS_HEADER_10 || header.pointOffset < header.headerSize)
        {
            error = "its header is broken (record length " + std::to_string(header.recordLength) + " for format " + std::to_string(header.format) + ", point offset " +
                    std::to_string(header.pointOffset) + ", " + std::to_string(header.pointCount) + " points)";
            return false;
        }
        if (!(header.scale.x != 0.0 && header.scale.y != 0.0 && header.scale.z != 0.0))
        {
            error = "its scale has a zero";
            return false;
        }
        if (!std::isfinite(header.scale.x + header.scale.y + header.scale.z) || !std::isfinite(header.offset.x + header.offset.y + header.offset.z))
        {
            error = "its scale or its offset is not a number";
            return false;
        }
        return true;
    }

    void readLasRecords(const LasReader &read, uint64_t fileSize, const LasHeader &header, LasRecords &records)
    {
        std::vector<uint8_t> block(header.pointOffset - header.headerSize);
        if (!block.empty() && !read(header.headerSize, block.size(), block.data()))
            return;
        size_t at = 0;
        for (uint32_t i = 0; i < header.vlrCount && at + LAS_VLR_HEADER <= block.size(); ++i)
        {
            const uint8_t *record = block.data() + at;
            const uint32_t id = readU16(record + 18);
            const size_t length = readU16(record + 20);
            if (at + LAS_VLR_HEADER + length > block.size())
                break;
            if (isUser(record + 2, "LASF_Projection") && id == WKT_RECORD)
            {
                const uint8_t *text = record + LAS_VLR_HEADER;
                records.coordinateSystem.assign(reinterpret_cast<const char *>(text), static_cast<size_t>(std::find(text, text + length, 0) - text));
            }
            else if (isUser(record + 2, "LASF_Projection"))
            {
                records.geoKeys.insert(records.geoKeys.end(), record, record + LAS_VLR_HEADER + length);
                ++records.geoKeyRecords;
            }
            if (isUser(record + 2, "laszip encoded") && id == LASZIP_RECORD)
                records.laszip.assign(record, record + LAS_VLR_HEADER + length);
            if (isUser(record + 2, "copc") && id == COPC_INFO_RECORD)
                records.copcInfo.assign(record + LAS_VLR_HEADER, record + LAS_VLR_HEADER + length);
            at += LAS_VLR_HEADER + length;
        }
        uint64_t evlr = header.evlrStart;
        for (uint32_t i = 0; i < header.evlrCount && evlr > 0; ++i)
        {
            uint8_t record[EVLR_HEADER] = {};
            if (evlr > fileSize || fileSize - evlr < EVLR_HEADER || !read(evlr, EVLR_HEADER, record))
                break;
            const uint64_t length = readU64(record + 20);
            // Past the end: a broken length, which could also wrap around to the same record for ever.
            if (length > fileSize - evlr - EVLR_HEADER)
                break;
            if (isUser(record + 2, "LASF_Projection") && readU16(record + 18) == WKT_RECORD && length < (64u << 20))
            {
                std::string text(static_cast<size_t>(length), '\0');
                if (read(evlr + EVLR_HEADER, length, text.data()))
                    records.coordinateSystem.assign(text.c_str());
            }
            evlr += EVLR_HEADER + length;
        }
        if (records.coordinateSystem.empty())
            records.coordinateSystem = makeGeoKeyWkt(records.geoKeys);
    }

    bool openLasFile(const std::string &path, std::ifstream &file, LasHeader &header, LasRecords &records, std::string &error)
    {
        file.open(pathFromUtf8(path), std::ios::binary | std::ios::ate);
        if (!file)
        {
            error = "it cannot be read";
            return false;
        }
        const auto fileSize = static_cast<uint64_t>(file.tellg());
        uint8_t bytes[LAS_HEADER_14] = {};
        file.seekg(0);
        file.read(reinterpret_cast<char *>(bytes), sizeof(bytes));
        const auto size = static_cast<size_t>(file.gcount());
        file.clear();
        if (!parseLasHeader(bytes, size, header, error))
            return false;
        if (header.pointCount > MAX_POINTS)
        {
            error = "it has " + std::to_string(header.pointCount) + " points, too many to read";
            return false;
        }
        if (header.pointOffset > fileSize)
        {
            error = "it ends before its point records start";
            return false;
        }
        const LasReader read = [&file](uint64_t offset, uint64_t size, void *data)
        {
            file.clear();
            file.seekg(static_cast<std::streamoff>(offset));
            return static_cast<bool>(file.read(static_cast<char *>(data), static_cast<std::streamsize>(size)));
        };
        readLasRecords(read, fileSize, header, records);
        file.clear();
        // LASzip marks a compressed file by its format's bit 7, or by a record of its own.
        header.compressed = header.compressed || !records.laszip.empty();
        if (!records.laszip.empty() && !isLaszipRecordValid(records.laszip, header))
        {
            error = "its LASzip record is broken";
            return false;
        }
        if (!header.compressed && header.pointOffset + header.pointCount * static_cast<uint64_t>(header.recordLength) > fileSize)
        {
            error = "it ends before the " + std::to_string(header.pointCount) + " points its header promises";
            return false;
        }
        file.clear();
        file.seekg(0);
        return true;
    }

    bool isLaszipRecordValid(const std::vector<uint8_t> &laszip, const LasHeader &header)
    {
        if (laszip.size() < LAS_VLR_HEADER + LASZIP_ITEMS)
            return false;
        const uint8_t *content = laszip.data() + LAS_VLR_HEADER;
        const size_t itemCount = readU16(content + LASZIP_ITEM_COUNT);
        if (readU16(content + LASZIP_CODER) != 0 || laszip.size() < LAS_VLR_HEADER + LASZIP_ITEMS + 6 * itemCount)
            return false;
        if (readU16(content) != LAYERED_CHUNKED)
            return true;
        const std::vector<LaszipItem> items = header.format >= 6 ? getLayeredItems(header) : std::vector<LaszipItem>();
        if (items.size() != itemCount)
            return false;
        for (size_t i = 0; i < itemCount; ++i)
        {
            const uint8_t *item = content + LASZIP_ITEMS + 6 * i;
            const uint32_t version = readU16(item + 4);
            if (readU16(item) != items[i].type || readU16(item + 2) != items[i].size || version < 3 || version > 4)
                return false;
        }
        return true;
    }

    bool isLazLayered(const std::vector<uint8_t> &laszip)
    {
        return laszip.size() > LAS_VLR_HEADER + 2 && readU16(laszip.data() + LAS_VLR_HEADER) == LAYERED_CHUNKED;
    }

    uint32_t getLazChunkPoints(const std::vector<uint8_t> &laszip)
    {
        const uint32_t points = readU32(laszip.data() + LAS_VLR_HEADER + LASZIP_CHUNK_SIZE);
        return points == VARIABLE_CHUNKS ? 0 : points;
    }

    bool areLazLayersValid(const uint8_t *chunk, size_t size, const LasHeader &header)
    {
        const size_t head = getLazChunkHead(header);
        return size >= head && getLazChunkBytes(chunk, head, header) <= size;
    }

    bool findLazChunks(std::istream &file, const LasHeader &header, const std::vector<uint8_t> &laszip, const std::atomic<bool> *cancel, std::vector<LazChunkPlace> &chunks, std::string &error)
    {
        file.clear();
        file.seekg(0, std::ios::end);
        const auto fileSize = static_cast<uint64_t>(file.tellg());
        const uint32_t chunkPoints = getLazChunkPoints(laszip);
        std::vector<uint8_t> head(getLazChunkHead(header));
        uint64_t found = 0;
        // The place of the chunk table comes first.
        for (uint64_t at = header.pointOffset + sizeof(uint64_t); found < header.pointCount;)
        {
            if (cancel != nullptr && *cancel)
            {
                error = "it was cancelled";
                return false;
            }
            file.seekg(static_cast<std::streamoff>(at));
            const bool read = static_cast<bool>(file.read(reinterpret_cast<char *>(head.data()), static_cast<std::streamsize>(head.size())));
            const uint64_t bytes = read ? getLazChunkBytes(head.data(), head.size(), header) : 0;
            const uint64_t left = header.pointCount - found;
            const uint64_t points = chunkPoints > 0 ? std::min<uint64_t>(chunkPoints, left) : readU32(head.data() + header.recordLength);
            if (!read || bytes > fileSize - at || bytes > MAX_CHUNK_BYTES || points == 0 || points > left)
            {
                error = "its points are damaged, or it ends after " + std::to_string(found) + " of its " + std::to_string(header.pointCount) + " points";
                file.clear();
                return false;
            }
            chunks.push_back({.offset = at, .bytes = bytes, .points = static_cast<uint32_t>(points)});
            found += points;
            at += bytes;
        }
        return true;
    }

    std::string makeLazChunkFile(const LasHeader &header, const std::vector<uint8_t> &laszip, uint32_t points, size_t chunkBytes, size_t &chunkStart)
    {
        const auto headerSize = static_cast<uint16_t>(LAS_HEADER_14);
        const auto pointOffset = static_cast<uint32_t>(LAS_HEADER_14 + laszip.size());
        const auto recordLength = static_cast<uint16_t>(header.recordLength);
        const uint32_t vlrCount = 1;
        const uint64_t pointCount = points;
        // LASzip takes a table right where the points start as "there is none".
        const auto noTable = static_cast<int64_t>(pointOffset);
        chunkStart = pointOffset + sizeof(noTable);
        std::string bytes(chunkStart + chunkBytes, '\0');
        writeBytes(bytes, 0, "LASF", 4);
        bytes[24] = 1;
        bytes[25] = 4;
        writeBytes(bytes, 94, &headerSize, sizeof(headerSize));
        writeBytes(bytes, 96, &pointOffset, sizeof(pointOffset));
        writeBytes(bytes, 100, &vlrCount, sizeof(vlrCount));
        bytes[104] = static_cast<char>(header.format | 0x80u);
        writeBytes(bytes, 105, &recordLength, sizeof(recordLength));
        writeBytes(bytes, 131, &header.scale, sizeof(header.scale));
        writeBytes(bytes, 155, &header.offset, sizeof(header.offset));
        writeBytes(bytes, 247, &pointCount, sizeof(pointCount));
        writeBytes(bytes, LAS_HEADER_14, laszip.data(), laszip.size());
        writeBytes(bytes, LAS_HEADER_14 + LAS_VLR_HEADER + LASZIP_CHUNK_SIZE, &points, sizeof(points));
        writeBytes(bytes, pointOffset, &noTable, sizeof(noTable));
        return bytes;
    }

    bool readLazChunk(std::istream &file, const LasHeader &header, const std::vector<uint8_t> &laszip, const LazChunkPlace &chunk, std::string &laz, std::string &error)
    {
        size_t start = 0;
        const auto size = static_cast<size_t>(chunk.bytes);
        laz = makeLazChunkFile(header, laszip, chunk.points, size, start);
        file.clear();
        file.seekg(static_cast<std::streamoff>(chunk.offset));
        const bool read = static_cast<bool>(file.read(laz.data() + start, static_cast<std::streamsize>(size)));
        // Again: the file may have changed.
        if (read && areLazLayersValid(reinterpret_cast<const uint8_t *>(laz.data()) + start, size, header))
            return true;
        error = "its points cannot be read";
        return false;
    }

    void addLasPoint(PointCloudData &cloud, std::vector<uint16_t> &rgb16, const PointCloudLoadOptions &options, const glm::dvec3 &stored, uint16_t intensity, uint32_t classification,
                     double gpsTime, uint32_t returnNumber, const uint16_t *rgb)
    {
        const glm::dvec3 position = options.zUpToYUp ? glm::dvec3(stored.x, stored.z, -stored.y) : stored;
        cloud.positions.push_back(position);
        for (const PointCloudScalar scalar : {options.scalar, options.moreScalars[0], options.moreScalars[1]})
        {
            if (scalar != PointCloudScalar::NONE)
                cloud.scalars.push_back(getScalar(scalar, intensity, classification, options.zUpToYUp ? position.y : position.z, gpsTime, returnNumber));
        }
        if (rgb != nullptr)
            rgb16.insert(rgb16.end(), rgb, rgb + 3);
    }

    bool hasWideColors(const std::vector<uint16_t> &rgb16)
    {
        return !rgb16.empty() && *std::max_element(rgb16.begin(), rgb16.end()) > 255;
    }

    void packLasColors(PointCloudData &cloud, const std::vector<uint16_t> &rgb16, bool wide)
    {
        cloud.colors.resize(rgb16.size() / 3);
        for (size_t i = 0; i < cloud.colors.size(); ++i)
        {
            uint32_t color = 0xFF000000u;
            for (uint32_t c = 0; c < 3; ++c)
            {
                const uint32_t value = rgb16[3 * i + c];
                color |= (wide ? value >> 8 : std::min(value, 255u)) << 8 * c;
            }
            cloud.colors[i] = color;
        }
    }

    bool readLazPoints(std::istream &stream, const LasHeader &header, const LasPointLayout &layout, const PointCloudLoadOptions &options, uint64_t count, PointCloudData &cloud,
                       std::vector<uint16_t> &rgb16, std::string &error)
    {
        laszip_POINTER reader = nullptr;
        if (laszip_create(&reader) != 0)
        {
            error = "LASzip could not open it";
            return false;
        }
        laszip_BOOL compressed = 0;
        bool read = laszip_open_reader_stream(reader, stream, &compressed) == 0;
        laszip_point *point = nullptr;
        read = read && laszip_get_point_pointer(reader, &point) == 0;
        for (uint64_t i = 0; read && i < count; ++i)
        {
            if (laszip_read_point(reader) != 0)
            {
                read = false;
                break;
            }
            const glm::dvec3 stored = glm::dvec3(point->X, point->Y, point->Z) * header.scale + header.offset;
            const uint32_t classification = layout.extended ? point->extended_classification : point->classification;
            const uint32_t returnNumber = layout.extended ? point->extended_return_number : point->return_number;
            addLasPoint(cloud, rgb16, options, stored, point->intensity, classification, point->gps_time, returnNumber, layout.rgb >= 0 ? point->rgb : nullptr);
        }
        if (!read)
        {
            laszip_CHAR *message = nullptr;
            laszip_get_error(reader, &message);
            error = "LASzip: " + std::string(message != nullptr ? message : "no message") + " (after " + std::to_string(cloud.positions.size()) + " points)";
        }
        laszip_close_reader(reader);
        laszip_destroy(reader);
        return read;
    }
}
