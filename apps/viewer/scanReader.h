// clang-format off
#pragma once

#include "scan.h"

#include "rasm/rasm.h"

#include <atomic>
#include <memory>
#include <string>
#include <thread>

namespace viewer
{

    // Opens scans in the background, one at a time: on a thread of its own, or in a web page (web/scanReader.cpp) in a
    // worker. A file asked for while another is read replaces it.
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
        // The file is being sorted, which can take minutes: progress is 0 to 1.
        bool                                isSorting(float& progress) const;
        // It can take long enough to offer the user a way out.
        bool                                isCancellable() const;
        // Once a frame. True when a file ended: scan holds it, or is null and error says why.
        bool                                update(std::unique_ptr<Scan>& scan, std::string& error);

    private:
        void                                start(const std::string& path);

        std::string                         path;
        std::string                         nextPath;
        std::unique_ptr<Scan>               result;                             // the thread's until done
        std::string                         resultError;
        std::atomic<float>                  progress        = -1.0f;            // of the sort, below 0 without one
#if defined(__EMSCRIPTEN__)
        std::shared_ptr<PageWorkers>        workers;                            // the first of them opens the file
#else
        rasm::Engine&                       engine;
        std::thread                         thread;
        std::atomic<bool>                   done            = false;
        std::atomic<bool>                   cancelled       = false;
#endif
    };

}
// clang-format on
