// clang-format off
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace viewer
{

    // The workers that read one scan for the web page, which has no threads: page.js makes them and gives each a node at a
    // time, and rasm_viewer_reader (reader.cpp) is their program. The first opens the scan, and the others join it.
    class PageWorkers
    {
    public:
        enum class Kind : uint32_t
        {
            NONE,
            SORTING,                                        // progress
            OPENED,                                         // bytes: packScan's
            FAILED,                                         // bytes: why the scan did not open, a sentence for the user
            NODE,                                           // node, bytes: packPoints'
            NODE_FAILED,                                    // node
            NODE_AGAIN,                                     // node: the connection was lost, ask again later
        };

        struct Message
        {
            Kind                            kind            = Kind::NONE;
            uint32_t                        node            = 0;
            uint32_t                        request         = 0;            // read's, with a node
            bool                            first           = false;        // read's
            float                           progress        = 0.0f;
            std::vector<char>               bytes;
        };

        // A file the user gave the page, by its name, or an address.
        explicit                            PageWorkers(const std::string& path);
                                            ~PageWorkers();                 // ends them, in the middle of their work
                                            PageWorkers(const PageWorkers&) = delete;
        PageWorkers&                        operator=(const PageWorkers&) = delete;
        // request comes back with the node's message. One that is not 0 is before all that waits (first), or after it and
        // after the nodes of request 0 that come later.
        void                                read(uint32_t node, uint32_t request, bool first);
        void                                dropLater();                    // forgets those that wait after the others
        // The next message, false when there is none.
        bool                                take(Message& message);

    private:
        int                                 id              = 0;            // page.js's
    };

}
// clang-format on
