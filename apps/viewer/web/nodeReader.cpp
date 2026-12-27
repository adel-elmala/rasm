#include "nodeReader.h"
#include "pageWorkers.h"
#include "readerMessages.h"

#include <algorithm>
#include <emscripten/emscripten.h>
#include <utility>

// NodeReader in the web page: its workers read the points, and the chunks are built here, a few in a frame.
namespace viewer
{
    namespace
    {
        // Of a frame's time, in milliseconds. The node that crosses it still ends, 2 to 5 of them.
        constexpr double BUILD_TIME = 3.0;
        constexpr double FIRST_WAIT = 250.0;
        constexpr double LONGEST_WAIT = 4000.0;
    }

    NodeReader::NodeReader(Scan &scan) : scan(scan)
    {
    }

    NodeReader::~NodeReader()
    {
        scan.workers.reset();
    }

    void NodeReader::read(const std::vector<uint32_t> &nodes)
    {
        for (const uint32_t node : nodes)
            scan.workers->read(node, 0, false);
    }

    void NodeReader::readPoints(uint32_t request, uint32_t node, bool first)
    {
        scan.workers->read(node, request, first);
    }

    void NodeReader::dropPoints()
    {
        std::erase_if(retries, [](const Retry &retry)
                      { return retry.request != 0 && !retry.first; });
        scan.workers->dropLater();
        if (retries.empty())
            retryWait = 0.0; // nothing is left that waits for the server
    }

    void NodeReader::takePoints(std::vector<ReadPoints> &ready)
    {
        ready.clear();
        ready.swap(donePoints);
    }

    void NodeReader::take(std::vector<ReadNode> &ready)
    {
        ready.clear();
        const double start = emscripten_get_now();
        while (!retries.empty() && retries.front().time <= start)
        {
            scan.workers->read(retries.front().node, retries.front().request, retries.front().first);
            retries.erase(retries.begin());
        }
        PageWorkers::Message message;
        while (emscripten_get_now() - start < BUILD_TIME && scan.workers->take(message))
        {
            if (message.kind == PageWorkers::Kind::NODE_AGAIN)
            {
                // Nodes that fail together wait together.
                if (retries.empty())
                    retryWait = std::clamp(2.0 * retryWait, FIRST_WAIT, LONGEST_WAIT);
                retries.push_back({.node = message.node, .request = message.request, .first = message.first, .time = retries.empty() ? start + retryWait : retries.back().time});
                continue;
            }
            retryWait = 0.0; // the server answers again, also when it refuses
            if (message.request != 0)
            {
                donePoints.push_back({.request = message.request, .node = message.node});
                if (message.kind == PageWorkers::Kind::NODE)
                    unpackPoints(message.bytes, donePoints.back().points);
                continue;
            }
            ReadNode node = {.node = message.node};
            if (message.kind == PageWorkers::Kind::NODE)
            {
                NodePoints points;
                unpackPoints(message.bytes, points);
                node.read = buildChunks(points, node.chunks);
                node.classes = points.classes;
            }
            ready.push_back(std::move(node));
        }
    }

    bool NodeReader::isWaiting() const
    {
        return retryWait > 0.0;
    }
}
