#include "assets/lasFormat.h"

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
        constexpr size_t LASZIP_ITEM_COUNT = 32;
        constexpr size_t LASZIP_ITEMS = 34;
        constexpr uint16_t LAYERED_CHUNKED = 3;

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

    void readLasRecords(std::istream &file, const LasHeader &header, LasRecords &records)
    {
        std::vector<uint8_t> block(header.pointOffset - header.headerSize);
        file.seekg(header.headerSize);
        if (!block.empty() && !file.read(reinterpret_cast<char *>(block.data()), static_cast<std::streamsize>(block.size())))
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
            if (isUser(record + 2, "laszip encoded") && id == LASZIP_RECORD)
                records.laszip.assign(record, record + LAS_VLR_HEADER + length);
            if (isUser(record + 2, "copc") && id == COPC_INFO_RECORD)
                records.copcInfo.assign(record + LAS_VLR_HEADER, record + LAS_VLR_HEADER + length);
            at += LAS_VLR_HEADER + length;
        }
        file.clear();
        file.seekg(0, std::ios::end);
        const auto fileSize = static_cast<uint64_t>(file.tellg());
        uint64_t evlr = header.evlrStart;
        for (uint32_t i = 0; i < header.evlrCount && evlr > 0; ++i)
        {
            uint8_t record[EVLR_HEADER] = {};
            file.clear();
            file.seekg(static_cast<std::streamoff>(evlr));
            if (!file.read(reinterpret_cast<char *>(record), EVLR_HEADER))
                break;
            const uint64_t length = readU64(record + 20);
            if (isUser(record + 2, "LASF_Projection") && readU16(record + 18) == WKT_RECORD && length < (64u << 20))
            {
                std::string text(static_cast<size_t>(length), '\0');
                if (file.read(text.data(), static_cast<std::streamsize>(length)))
                    records.coordinateSystem.assign(text.c_str());
            }
            // Past the end: a broken length, which could also wrap around to the same record for ever.
            if (length > fileSize - evlr - EVLR_HEADER)
                break;
            evlr += EVLR_HEADER + length;
        }
        file.clear();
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

    bool areLazLayersValid(const uint8_t *chunk, size_t size, const LasHeader &header)
    {
        size_t layers = 0;
        for (const LaszipItem &item : getLayeredItems(header))
            layers += item.layers;
        const size_t sizes = header.recordLength + 4;
        if (size < sizes + 4 * layers)
            return false;
        uint64_t total = sizes + 4 * layers;
        for (size_t i = 0; i < layers; ++i)
            total += readU32(chunk + sizes + 4 * i);
        return total <= size;
    }

    void addLasPoint(PointCloudData &cloud, std::vector<uint16_t> &rgb16, const PointCloudLoadOptions &options, const glm::dvec3 &stored, uint16_t intensity, uint32_t classification,
                  double gpsTime, uint32_t returnNumber, const uint16_t *rgb)
    {
        const glm::dvec3 position = options.zUpToYUp ? glm::dvec3(stored.x, stored.z, -stored.y) : stored;
        cloud.positions.push_back(position);
        if (options.scalar != PointCloudScalar::NONE)
            cloud.scalars.push_back(getScalar(options.scalar, intensity, classification, options.zUpToYUp ? position.y : position.z, gpsTime, returnNumber));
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
