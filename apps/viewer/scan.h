// clang-format off
#pragma once

#include "httpFile.h"

#include "rasm/copcFile.h"
#include "rasm/rasm.h"

#include "glm/glm.hpp"

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace viewer
{

    // A scan as an octree in a file, whose nodes are read when they are needed: a COPC file is one already, on the disk or
    // at a web address, and another file is sorted into one, a copy that the next opening finds (sortedFiles.h). Its coordinates stay the file's: the world is the file's space, and up says which way
    // is up in it.
    struct Scan
    {
        std::string                         path;                               // or a web address
        std::string                         name;                               // the path's last part
        std::string                         format;                             // "LAZ 1.4, point format 7"
        std::string                         coordinateSystem;                   // its name, empty when the file has none
        std::unique_ptr<HttpFile>           web;                                // a web address's, which file reads from
        std::atomic<bool>                   closing         = false;            // set before the scan goes: a read from the web ends early
        std::unique_ptr<rasm::CopcFile>     file;                               // the scan, or its sorted copy
        uint64_t                            pointCount      = 0;
        bool                                hasColors       = false;
        bool                                earthCentered   = false;
        glm::dvec3                          up              = glm::dvec3(0.0, 0.0, 1.0);
        glm::dvec3                          north           = glm::dvec3(0.0, 1.0, 0.0);
        glm::dvec3                          size            = glm::dvec3(0.0);  // of its bounds, along the file's axes
        glm::dvec3                          viewCenter      = glm::dvec3(0.0);  // the middle of its points without the outermost ones (a bird, a stray return)
        double                              viewRadius      = 1.0;
        rasm::ScalarRange                   heights         = {};               // the same, of the heights
    };

    // What another thread sees of a read, and how it stops it.
    struct ReadState
    {
        std::atomic<bool>                   sorting         = false;            // the file is being sorted, which can take minutes
        std::atomic<float>                  progress        = 0.0f;             // of it, 0 to 1
        std::atomic<bool>                   cancel          = false;
    };

    // Opens a LAS or LAZ file, and sorts it first when it has no sorted copy, or a COPC file at a web address. False with
    // the reason in error, a sentence for the user.
    bool                                    readScan(rasm::Engine& engine, const std::string& path, Scan& scan, ReadState& state, std::string& error);

    // The node's points for the GPU, with their heights in the file's unit: none for a node without points, more than one
    // chunk for a node with many. False when they could not be read. Safe on any thread.
    bool                                    buildNode(const Scan& scan, uint32_t node, std::vector<rasm::MeshBuild>& chunks);

    // Reads scans on a thread of its own, one at a time. A file asked for while another is read replaces it.
    class ScanReader
    {
    public:
        explicit                            ScanReader(rasm::Engine& engine);
                                            ~ScanReader();                      // stops the read, and waits for that
                                            ScanReader(const ScanReader&) = delete;
        ScanReader&                         operator=(const ScanReader&) = delete;
        void                                open(const std::string& path);
        void                                cancel();
        // The file being read, empty when there is none.
        const std::string&                  getPath() const;
        const ReadState&                    getState() const;
        // Once a frame. True when a file ended: scan holds it, or is null and error says why.
        bool                                update(std::unique_ptr<Scan>& scan, std::string& error);

    private:
        void                                start(const std::string& path);

        rasm::Engine&                       engine;
        std::thread                         thread;
        std::atomic<bool>                   done            = false;
        ReadState                           state;
        std::string                         path;
        std::string                         nextPath;
        std::unique_ptr<Scan>               result;                             // the thread's until done
        std::string                         resultError;
    };

}
// clang-format on
