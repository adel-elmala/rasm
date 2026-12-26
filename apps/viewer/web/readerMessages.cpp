#include "readerMessages.h"

#include <cstring>
#include <string>
#include <type_traits>

namespace viewer
{
    namespace
    {
        static_assert(std::is_trivially_copyable_v<ScanFacts>);
        static_assert(std::is_trivially_copyable_v<rasm::PointCloudNode>);

        void add(std::vector<char> &bytes, const void *data, size_t size)
        {
            const char *from = static_cast<const char *>(data);
            bytes.insert(bytes.end(), from, from + size);
        }

        void addText(std::vector<char> &bytes, const std::string &text)
        {
            const size_t size = text.size();
            add(bytes, &size, sizeof(size));
            add(bytes, text.data(), size);
        }

        void take(const char *&from, void *data, size_t size)
        {
            if (size > 0)
                std::memcpy(data, from, size);
            from += size;
        }

        void takeText(const char *&from, std::string &text)
        {
            size_t size = 0;
            take(from, &size, sizeof(size));
            text.assign(from, size);
            from += size;
        }
    }

    std::vector<char> packScan(const Scan &scan)
    {
        std::vector<char> bytes;
        const ScanFacts &facts = scan;
        const size_t count = scan.nodes.size();
        add(bytes, &facts, sizeof(facts));
        addText(bytes, scan.name);
        addText(bytes, scan.format);
        addText(bytes, scan.coordinateSystem);
        add(bytes, &count, sizeof(count));
        add(bytes, scan.nodes.data(), count * sizeof(rasm::PointCloudNode));
        return bytes;
    }

    void unpackScan(const std::vector<char> &bytes, Scan &scan)
    {
        const char *from = bytes.data();
        ScanFacts &facts = scan;
        size_t count = 0;
        take(from, &facts, sizeof(facts));
        takeText(from, scan.name);
        takeText(from, scan.format);
        takeText(from, scan.coordinateSystem);
        take(from, &count, sizeof(count));
        scan.nodes.resize(count);
        take(from, scan.nodes.data(), count * sizeof(rasm::PointCloudNode));
    }

    std::vector<char> packPoints(const NodePoints &points)
    {
        std::vector<char> bytes;
        const size_t count = points.positions.size();
        const size_t colorCount = points.colors.size();
        bytes.reserve(sizeof(count) + sizeof(colorCount) + sizeof(points.spacing) + count * (sizeof(glm::vec3) + sizeof(float)) + colorCount * sizeof(uint32_t));
        add(bytes, &count, sizeof(count));
        add(bytes, &colorCount, sizeof(colorCount));
        add(bytes, &points.spacing, sizeof(points.spacing));
        add(bytes, points.positions.data(), count * sizeof(glm::vec3));
        add(bytes, points.heights.data(), count * sizeof(float));
        add(bytes, points.colors.data(), colorCount * sizeof(uint32_t));
        return bytes;
    }

    void unpackPoints(const std::vector<char> &bytes, NodePoints &points)
    {
        const char *from = bytes.data();
        size_t count = 0;
        size_t colorCount = 0;
        take(from, &count, sizeof(count));
        take(from, &colorCount, sizeof(colorCount));
        take(from, &points.spacing, sizeof(points.spacing));
        points.positions.resize(count);
        points.heights.resize(count);
        points.colors.resize(colorCount);
        take(from, points.positions.data(), count * sizeof(glm::vec3));
        take(from, points.heights.data(), count * sizeof(float));
        take(from, points.colors.data(), colorCount * sizeof(uint32_t));
    }
}
