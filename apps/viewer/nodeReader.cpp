#include "nodeReader.h"

#include <exception>
#include <iterator>
#include <utility>

namespace viewer
{
    namespace
    {
        constexpr uint32_t FILE_THREADS = 4;
        constexpr uint32_t WEB_THREADS = 8; // most of their time they wait for the server
    }

    NodeReader::NodeReader(Scan &scan) : scan(scan)
    {
        for (uint32_t t = 0; t < (scan.web ? WEB_THREADS : FILE_THREADS); ++t)
            threads.emplace_back([this]()
                                 { work(); });
    }

    NodeReader::~NodeReader()
    {
        scan.closing = true;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            stop = true;
        }
        wake.notify_all();
        for (std::thread &thread : threads)
            thread.join();
    }

    void NodeReader::read(const std::vector<uint32_t> &nodes)
    {
        if (nodes.empty())
            return;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            queued.insert(queued.end(), nodes.begin(), nodes.end());
        }
        wake.notify_all();
    }

    void NodeReader::take(std::vector<ReadNode> &ready)
    {
        ready.clear();
        const std::lock_guard<std::mutex> lock(mutex);
        ready.swap(done);
    }

    bool NodeReader::isWaiting() const
    {
        return scan.web && scan.web->isWaiting();
    }

    // Below the main thread, like RASM's own workers.
    void NodeReader::work()
    {
        rasm::lowerThreadPriority();
        for (;;)
        {
            ReadNode job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [this]()
                          { return stop || !queued.empty(); });
                if (stop)
                    return;
                job.node = queued.front();
                queued.pop_front();
            }
            try
            {
                NodePoints points;
                job.read = readNodePoints(scan, job.node, points) && buildChunks(points, job.chunks);
                job.classes = points.classes;
            }
            catch (const std::exception &) // no memory for it
            {
                job.chunks.clear();
            }
            const std::lock_guard<std::mutex> lock(mutex);
            done.push_back(std::move(job));
        }
    }
}
