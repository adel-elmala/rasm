// clang-format off
#pragma once

#include "rasm/assetLoader.h"
#include "rasm/pointCloudOctree.h"

#include "glm/glm.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rasm
{

    struct CopcInfo
    {
        glm::dvec3                          boundsMin       = glm::dvec3(0.0);      // of its points, as its header has them
        glm::dvec3                          boundsMax       = glm::dvec3(0.0);
        std::string                         coordinateSystem;                       // the OGC WKT, empty without
        uint64_t                            pointCount      = 0;
        uint32_t                            pointFormat     = 0;                    // 6 to 8
        bool                                hasColors       = false;                // its point format has them: they can still all be black
    };

    // A COPC file that is not on the disk, such as one on a web server: only the ranges that are needed are asked for.
    struct CopcSource
    {
        std::string                         name;                                   // for the log
        uint64_t                            size            = 0;                    // the whole file's
        // Fills bytes with size bytes from offset, a range inside the file. False with the reason in error. open calls it,
        // and then every thread that calls readNode, several at once.
        std::function<bool(uint64_t offset, uint64_t size, char* bytes, std::string& error)> read;
    };

    struct CopcRange
    {
        uint64_t                            offset          = 0;
        uint64_t                            size            = 0;
    };

    // A cloud optimized point cloud (COPC, copc.io): a LAZ 1.4 file whose points are sorted into an octree, each node
    // compressed on its own. Opening it reads the tree, not the points, and each node is read when it is needed, so a
    // file larger than memory opens as fast as a small one. A node's children add detail to its points.
    class CopcFile
    {
    public:
                                            CopcFile();
                                            ~CopcFile();
                                            CopcFile(const CopcFile&) = delete;
        CopcFile&                           operator=(const CopcFile&) = delete;
        // A UTF-8 path, opened as given (AssetLoader::resolveAssetPath finds an asset's). False with the reason in error,
        // which is not logged: a LAS or LAZ file that is not COPC is loadPointCloud's. The file stays open.
        bool                                open(const std::string& path, std::string& error);
        // The same from a source. It takes a few reads, one after another, and a node one more.
        bool                                open(CopcSource source, std::string& error);
        const CopcInfo&                     getInfo() const;
        // The root first, each node before its children. Their firstPoint is 0: a node's points come from readNode. A
        // node can have none, and more than MAX_POINT_CHUNK_POINTS.
        const std::vector<PointCloudNode>&  getNodes() const;
        // One node's points, in the file's coordinates, with their colors and one scalar. Safe on any thread, several at
        // once. False with an error in the log and in cloud.error when the node cannot be read.
        bool                                readNode(uint32_t node, PointCloudScalar scalar, PointCloudData& cloud) const;
        // The same with up to three scalars: options as for a whole file, without headerOnly.
        bool                                readNode(uint32_t node, const PointCloudLoadOptions& options, PointCloudData& cloud) const;
        // The one range readNode reads from the file, for a program that fetches it first. Size 0 for a node without points.
        CopcRange                           getNodeRange(uint32_t node) const;

        struct Impl;

    private:
        std::unique_ptr<Impl>               impl;
    };

}
// clang-format on
