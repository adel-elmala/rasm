// clang-format off
#pragma once

#include "rasm/assetLoader.h"

#include "glm/glm.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <istream>
#include <string>
#include <vector>

// The parts of a LAS or LAZ file that loadPointCloud and CopcFile both read.
namespace rasm
{

    constexpr size_t        LAS_HEADER_14       = 375;
    constexpr size_t        LAS_HEADER_10       = 227;
    constexpr size_t        LAS_VLR_HEADER      = 54;

    // The public header block (LAS 1.4 R15, table 3), the fields a reader needs.
    struct LasHeader
    {
        uint32_t            versionMinor        = 0;
        uint32_t            headerSize          = 0;
        uint32_t            pointOffset         = 0;
        uint32_t            vlrCount            = 0;
        uint32_t            format              = 0;
        uint32_t            recordLength        = 0;
        uint64_t            pointCount          = 0;
        glm::dvec3          scale               = glm::dvec3(1.0);
        glm::dvec3          offset              = glm::dvec3(0.0);
        glm::dvec3          boundsMin           = glm::dvec3(0.0);
        glm::dvec3          boundsMax           = glm::dvec3(0.0);
        uint64_t            evlrStart           = 0;
        uint32_t            evlrCount           = 0;
        bool                compressed          = false;
    };

    // Where a point format keeps its fields, in bytes from the record's start; -1: it has none.
    struct LasPointLayout
    {
        uint32_t            size                = 0;
        int32_t             gpsTime             = -1;
        int32_t             rgb                 = -1;
        bool                extended            = false;    // formats 6 to 10: a byte of 4-bit return numbers, the classification a byte of its own
    };

    // What the variable length records say.
    struct LasRecords
    {
        std::string             coordinateSystem;           // the WKT, also made from geoKeys, empty without
        std::vector<uint8_t>    laszip;                     // LASzip's record with its header, empty for a file that is not compressed
        std::vector<uint8_t>    copcInfo;                   // the COPC info record's content, empty without
        std::vector<uint8_t>    geoKeys;                    // the GeoTIFF records of older files, each whole, one after the other
        uint32_t                geoKeyRecords       = 0;
    };

    // A chunk of a LAZ file: LASzip compresses each one alone.
    struct LazChunkPlace
    {
        uint64_t            offset              = 0;
        uint64_t            bytes               = 0;
        uint32_t            points              = 0;
    };

    uint16_t                readU16(const uint8_t* bytes);
    uint32_t                readU32(const uint8_t* bytes);
    int32_t                 readI32(const uint8_t* bytes);
    uint64_t                readU64(const uint8_t* bytes);
    double                  readF64(const uint8_t* bytes);
    glm::dvec3              readDvec3(const uint8_t* bytes, size_t stride);

    bool                    getLasPointLayout(uint32_t format, LasPointLayout& layout);
    bool                    parseLasHeader(const uint8_t* bytes, size_t size, LasHeader& header, std::string& error);
    // header.pointOffset must lie inside the file, and read gives a range inside it.
    using LasReader = std::function<bool(uint64_t offset, uint64_t size, void* bytes)>;
    void                    readLasRecords(const LasReader& read, uint64_t fileSize, const LasHeader& header, LasRecords& records);
    // Opens a file and checks what its header promises: its records and, uncompressed, its points must fit in it, so a
    // broken header makes no reader allocate what the file cannot hold. header.compressed is right after it.
    bool                    openLasFile(const std::string& path, std::ifstream& file, LasHeader& header, LasRecords& records, std::string& error);
    // LASzip trusts its record, its table of chunks and the sizes in a chunk: a damaged one makes it write past its buffers,
    // or seek for ever. These find such a file first, and the points of LAS 1.4's formats (layered chunks, compressor 3) are
    // then read a chunk at a time, each as a file of its own. A record that is not layered is left to LASzip.
    bool                    isLaszipRecordValid(const std::vector<uint8_t>& laszip, const LasHeader& header);
    bool                    isLazLayered(const std::vector<uint8_t>& laszip);
    // The points in each chunk but the last; 0: each chunk has a number of its own.
    uint32_t                getLazChunkPoints(const std::vector<uint8_t>& laszip);
    // A layered chunk starts with a whole point, a count and the size of each of its layers, which follow.
    bool                    areLazLayersValid(const uint8_t* chunk, size_t size, const LasHeader& header);
    // The chunks of a layered file's points, from the first to the last, without the file's table. cancel may be null.
    bool                    findLazChunks(std::istream& file, const LasHeader& header, const std::vector<uint8_t>& laszip, const std::atomic<bool>* cancel,
                                          std::vector<LazChunkPlace>& chunks, std::string& error);
    // LASzip reads whole files: this is one whose only chunk goes to chunkStart, up to the end.
    std::string             makeLazChunkFile(const LasHeader& header, const std::vector<uint8_t>& laszip, uint32_t points, size_t chunkBytes, size_t& chunkStart);
    // That file with the chunk in it.
    bool                    readLazChunk(std::istream& file, const LasHeader& header, const std::vector<uint8_t>& laszip, const LazChunkPlace& chunk, std::string& laz, std::string& error);
    // A point's fields into the cloud; rgb16 keeps the 16-bit colors until the file says 8 or 16 bits. rgb null: none.
    void                    addLasPoint(PointCloudData& cloud, std::vector<uint16_t>& rgb16, const PointCloudLoadOptions& options, const glm::dvec3& stored, uint16_t intensity,
                                        uint32_t classification, double gpsTime, uint32_t returnNumber, const uint16_t* rgb);
    // LAS colors are 16 bits a channel, but many files keep 8-bit values in them: wide says which this one has.
    bool                    hasWideColors(const std::vector<uint16_t>& rgb16);
    void                    packLasColors(PointCloudData& cloud, const std::vector<uint16_t>& rgb16, bool wide);
    // Adds count points of a LAZ stream, header included, through LASzip.
    bool                    readLazPoints(std::istream& stream, const LasHeader& header, const LasPointLayout& layout, const PointCloudLoadOptions& options, uint64_t count,
                                          PointCloudData& cloud, std::vector<uint16_t>& rgb16, std::string& error);

}
// clang-format on
