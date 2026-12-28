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
            for (const uint32_t node : nodes)
                queued.push_back({.node = node});
        }
        wake.notify_all();
    }

    void NodeReader::take(std::vector<ReadNode> &ready)
    {
        ready.clear();
        const std::lock_guard<std::mutex> lock(mutex);
        ready.swap(done);
    }

    void NodeReader::readPoints(uint32_t request, uint32_t node, bool first)
    {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            if (first)
                queued.push_front({.node = node, .request = request});
            else
                later.push_back({.node = node, .request = request});
        }
        wake.notify_one();
    }

    void NodeReader::dropPoints()
    {
        const std::lock_guard<std::mutex> lock(mutex);
        later.clear();
    }

    void NodeReader::takePoints(std::vector<ReadPoints> &ready)
    {
        ready.clear();
        const std::lock_guard<std::mutex> lock(mutex);
        ready.swap(donePoints);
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
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [this]()
                          { return stop || !queued.empty() || !later.empty(); });
                if (stop)
                    return;
                std::deque<Job> &jobs = queued.empty() ? later : queued;
                job = jobs.front();
                jobs.pop_front();
            }
            ReadNode node = {.node = job.node};
            ReadPoints read = {.request = job.request, .node = job.node};
            try
            {
                if (!readNodePoints(scan, job.node, read.points))
                    read.points = {};
                else if (job.request == 0)
                    node.read = buildChunks(read.points, node.chunks);
                node.classes = read.points.classes;
            }
            catch (const std::exception &) // no memory for it
            {
                node.chunks.clear();
                read.points = {};
            }
            const std::lock_guard<std::mutex> lock(mutex);
            if (job.request != 0)
                donePoints.push_back(std::move(read));
            else
                done.push_back(std::move(node));
        }
    }
}
