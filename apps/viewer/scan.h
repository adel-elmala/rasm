// clang-format off
#pragma once

#include "coordinateSystem.h"
#include "httpFile.h"

#include "rasm/copcFile.h"
#include "rasm/rasm.h"

#include "glm/glm.hpp"

#include <array>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace viewer
{

    constexpr uint32_t                      GROUND_CELLS    = 32;           // per side of ScanFacts::ground

    class PageWorkers; // web/pageWorkers.h

    // What the view needs to know of a scan. Its coordinates stay the file's: the world is the file's space, and up says
    // which way is up in it.
    struct ScanFacts
    {
        uint64_t                            pointCount      = 0;
        bool                                hasColors       = false;
        bool                                hasIntensities  = false;            // they differ, in the points measured when it opens
        bool                                hasClasses      = false;            // some of those points are classified
        bool                                earthCentered   = false;
        glm::dvec3                          up              = glm::dvec3(0.0, 0.0, 1.0);
        glm::dvec3                          north           = glm::dvec3(0.0, 1.0, 0.0);
        glm::dvec3                          size            = glm::dvec3(0.0);  // of its bounds, along the file's axes
        glm::dvec3                          viewCenter      = glm::dvec3(0.0);  // the middle of its points without the outermost ones (a bird, a stray return)
        double                              viewRadius      = 1.0;
        rasm::ScalarRange                   heights         = {};               // the same, of the heights
        rasm::ScalarRange                   intensities     = {};               // the same, of the intensities
        double                              lowest          = 0.0;              // the height with a thousandth of the points under it: a hollow is over it, a stray return is not
        double                              groundReach     = 1.0;              // from viewCenter to the sides of ground's square, along north and across it
        std::array<glm::vec3, GROUND_CELLS * GROUND_CELLS> ground;              // each cell's lowest point, from viewCenter: near the ground in most cells. NaN without a point
        CoordinateSystem                    system          = {};               // NONE when its place on Earth is not known
    };

    // A scan as an octree in a file, whose nodes are read when they are needed: a COPC file is one already, on the disk or
    // at a web address, and another file is sorted into one, a copy that the next opening finds (sortedFiles.h).
    struct Scan : ScanFacts
    {
        std::string                         name;                               // its path's last part
        std::string                         format;                             // "LAZ 1.4, point format 7"
        std::string                         coordinateSystem;                   // its name, empty when the file has none
        std::vector<rasm::PointCloudNode>   nodes;                              // the octree, the root first
        std::unique_ptr<HttpFile>           web;                                // a web address's, which file reads from
        std::atomic<bool>                   closing         = false;            // set before the scan goes: a read from the web ends early
        std::unique_ptr<rasm::CopcFile>     file;                               // the scan, or its sorted copy. In a web page only the workers have it
        std::shared_ptr<PageWorkers>        workers;                            // a web page's, which read its nodes
    };

    // Along the scan's up, as ScanFacts::heights: from the view's middle for an Earth-centered scan, else z as the file has it.
    inline double                           getHeight(const ScanFacts& scan, const glm::dvec3& position) { return scan.earthCentered ? glm::dot(position - scan.viewCenter, scan.up) : position.z; }

    // Which of a point's scalars is which (rasm::PointMaterial::scalar).
    constexpr uint32_t                      HEIGHT_SCALAR       = 0;        // in the file's unit
    constexpr uint32_t                      INTENSITY_SCALAR    = 1;
    constexpr uint32_t                      CLASS_SCALAR        = 2;

    using PointClasses                      = std::bitset<256>;             // the classes that some points have

    // A node's points for the GPU: offsets from the node's centre.
    struct NodePoints
    {
        std::vector<glm::vec3>              positions;
        std::vector<uint32_t>               colors;                             // empty without
        std::vector<float>                  scalars;                            // scalarCount for each point
        uint32_t                            scalarCount     = 1;                // 3 for a scan with intensities or classes
        PointClasses                        classes;
        float                               spacing         = 0.0f;
    };

    // Opens a LAS or LAZ file, and sorts it first when it has no sorted copy, or a COPC file at a web address. sorting is
    // called when the sort starts and now and then while it runs, with 0 to 1. False with the reason in error, a sentence
    // for the user.
    bool                                    readScan(const std::string& source, Scan& scan, const std::atomic<bool>& cancel, const std::function<void(float)>& sorting, std::string& error);

    // Opens scan.web and scan.file at an address, and nothing more. False with the reason.
    bool                                    openWebScan(const std::string& url, Scan& scan, const std::atomic<bool>& cancel, std::string& reason);

    // One node's points, none for a node without. False when they could not be read. Safe on any thread.
    bool                                    readNodePoints(const Scan& scan, uint32_t node, NodePoints& points);
    // Their chunks, more than one for many points. False for points that do not fit their node. Safe on any thread.
    bool                                    buildChunks(const NodePoints& points, std::vector<rasm::MeshBuild>& chunks);

}
// clang-format on
