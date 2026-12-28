#include "shareLink.h"

#include "httpFile.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace viewer
{
    namespace
    {
        // By ColorMode.
        constexpr const char *COLOR_NAMES[] = {"own", "height", "intensity", "class"};
        // Of a scan's radius: as far as its map goes around it.
        constexpr double FARTHEST_CENTER = 20.0;
        // The same, for any place in a link: a camera farther away has no numbers to draw with.
        constexpr double FARTHEST = 1e6;
        // Of a file's name, in bytes: it is shown to the reader.
        constexpr size_t LONGEST_NAME = 200;
    }

    namespace
    {
        // To a tenth of a millimetre, or of whatever the file counts in, without zeros at the end.
        std::string writeNumber(double value)
        {
            char digits[352]; // the largest double has 309 digits
            std::snprintf(digits, sizeof(digits), "%.4f", value);
            std::string text = digits;
            text.erase(text.find_last_not_of('0') + 1);
            if (text.back() == '.')
                text.pop_back();
            return text == "-0" ? "0" : text;
        }

        std::string writePoint(const glm::dvec3 &point)
        {
            return writeNumber(point.x) + "," + writeNumber(point.y) + "," + writeNumber(point.z);
        }

        // Numbers with , or / between them. None for a text with anything else in it, or another count.
        std::vector<double> readNumbers(const std::string &text, size_t count)
        {
            std::vector<double> numbers;
            for (const char *at = text.c_str();;)
            {
                char *end = nullptr;
                numbers.push_back(std::strtod(at, &end));
                if (end == at || !std::isfinite(numbers.back()) || (*end != '\0' && *end != ',' && *end != '/'))
                    return {};
                if (*end == '\0')
                    break;
                at = end + 1;
            }
            return numbers.size() == count ? numbers : std::vector<double>();
        }

        std::string encode(const std::string &text)
        {
            std::string encoded;
            for (const char c : text)
            {
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || std::strchr("-_.~/:", c) != nullptr)
                {
                    encoded += c;
                    continue;
                }
                char digits[4];
                std::snprintf(digits, sizeof(digits), "%%%02X", static_cast<unsigned>(static_cast<unsigned char>(c)));
                encoded += digits;
            }
            return encoded;
        }

        std::string decode(const std::string &text)
        {
            std::string decoded;
            for (size_t i = 0; i < text.size(); ++i)
            {
                const std::string digits = text[i] == '%' ? text.substr(i + 1, 2) : "";
                if (digits.size() == 2 && digits.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
                {
                    decoded += static_cast<char>(std::strtol(digits.c_str(), nullptr, 16));
                    i += 2;
                }
                else
                    decoded += text[i];
                // No line ends or terminal commands in what the reader sees.
                const auto byte = static_cast<unsigned char>(decoded.back());
                if (byte < 32 || byte == 127)
                    decoded.back() = '_';
            }
            return decoded;
        }

        void readPart(const std::string &name, const std::string &value, SharedView &view)
        {
            if (name == "scan" && isWebAddress(value)) // never a file of the reader's computer
                view.scan = value;
            else if (name == "file")
                view.file = value.substr(0, LONGEST_NAME);
            else if (name == "view")
            {
                const std::vector<double> n = readNumbers(value, 6);
                if (n.empty() || (n[0] == n[3] && n[1] == n[4] && n[2] == n[5]))
                    return;
                view.hasCamera = true;
                view.eye = glm::dvec3(n[0], n[1], n[2]);
                view.center = glm::dvec3(n[3], n[4], n[5]);
            }
            else if (name == "color")
            {
                for (uint32_t mode = 0; mode < static_cast<uint32_t>(ColorMode::COUNT); ++mode)
                    view.color = value == COLOR_NAMES[mode] ? static_cast<ColorMode>(mode) : view.color;
            }
            else if (name == "box")
            {
                const std::vector<double> n = readNumbers(value, 7);
                if (n.empty() || !(std::min({n[3], n[4], n[5]}) > 0.0))
                    return;
                view.cut.box = true;
                view.boxCenter = glm::dvec3(n[0], n[1], n[2]);
                view.cut.boxHalfSize = glm::dvec3(n[3], n[4], n[5]);
                view.cut.boxTurn = static_cast<float>(std::remainder(n[6], 180.0));
            }
            else if (name == "plane")
            {
                const std::vector<double> n = readNumbers(value, 6);
                if (n.empty())
                    return;
                view.cut.plane = true;
                view.planePoint = glm::dvec3(n[0], n[1], n[2]);
                view.cut.planeTurn = static_cast<float>(std::remainder(n[3], 360.0));
                view.cut.planeTilt = static_cast<float>(std::clamp(n[4], 0.0, 90.0));
                view.cut.planeFlipped = n[5] != 0.0;
            }
            else if (name == "measure")
            {
                Measurement measurement;
                if (parseMeasurement(value, measurement))
                    view.measurements.push_back(measurement);
            }
            else if (name == "zone" && !value.empty())
            {
                const std::vector<double> n = readNumbers(value.substr(0, value.size() - 1), 1);
                if (n.empty() || n[0] < 1.0 || n[0] > 60.0 || (value.back() != 'N' && value.back() != 'S'))
                    return;
                view.utmZone = static_cast<int>(n[0]);
                view.utmSouth = value.back() == 'S';
            }
            else if (name == "map")
            {
                view.map = value != "off";
                view.terrain = value != "flat";
            }
        }
    }

    std::string writeLink(const std::string &page, const SharedView &view)
    {
        std::string link = page + "#";
        if (!view.scan.empty())
            link += "scan=" + encode(view.scan);
        else
            link += "file=" + encode(view.file);
        if (view.hasCamera)
            link += "&view=" + writePoint(view.eye) + "/" + writePoint(view.center);
        if (view.color != ColorMode::COUNT)
            link += std::string("&color=") + COLOR_NAMES[static_cast<uint32_t>(view.color)];
        if (view.cut.box)
            link += "&box=" + writePoint(view.boxCenter) + "/" + writePoint(view.cut.boxHalfSize) + "/" + writeNumber(static_cast<double>(view.cut.boxTurn));
        if (view.cut.plane)
            link += "&plane=" + writePoint(view.planePoint) + "/" + writeNumber(static_cast<double>(view.cut.planeTurn)) + "," + writeNumber(static_cast<double>(view.cut.planeTilt)) + (view.cut.planeFlipped ? ",1" : ",0");
        for (const Measurement &measurement : view.measurements)
        {
            link += "&measure=";
            for (size_t i = 0; i < measurement.points.size(); ++i)
                link += (i > 0 ? "/" : "") + writePoint(measurement.points[i]);
        }
        if (view.utmZone > 0)
            link += "&zone=" + std::to_string(view.utmZone) + (view.utmSouth ? "S" : "N");
        if (!view.map)
            link += "&map=off";
        else if (!view.terrain)
            link += "&map=flat";
        return link;
    }

    bool isViewerLink(const std::string &text)
    {
        return isWebAddress(text) && getAddressName(text) == getAddressName(VIEWER_PAGE);
    }

    SharedView readLink(const std::string &link)
    {
        SharedView view;
        if (link.size() > MAX_LINK_LENGTH)
            return view;
        for (size_t at = link.find_first_of("?#"); at != std::string::npos;)
        {
            const size_t next = link.find_first_of("&#", at + 1);
            const std::string part = link.substr(at + 1, next == std::string::npos ? next : next - at - 1);
            const size_t equals = part.find('=');
            if (equals != std::string::npos)
                readPart(part.substr(0, equals), decode(part.substr(equals + 1)), view);
            at = next;
        }
        return view;
    }

    void shareCut(const Cut &cut, const ScanFacts &scan, SharedView &view)
    {
        view.cut = cut;
        view.boxCenter = getBoxCenter(cut, scan);
        view.planePoint = getPlaneCenter(cut, scan);
    }

    Cut getSharedCut(const SharedView &view, const ScanFacts &scan)
    {
        const ScanAxes axes = getScanAxes(scan);
        Cut cut = makeCut(scan);
        if (view.cut.box)
        {
            const glm::dvec3 offset = view.boxCenter - scan.viewCenter;
            cut.box = true;
            cut.boxCenter = glm::dvec3(glm::dot(offset, axes.east), glm::dot(offset, axes.north), glm::dot(offset, axes.up));
            cut.boxHalfSize = view.cut.boxHalfSize;
            cut.boxTurn = view.cut.boxTurn;
        }
        if (view.cut.plane)
        {
            cut.plane = true;
            cut.planeTurn = view.cut.planeTurn;
            cut.planeTilt = view.cut.planeTilt;
            cut.planeFlipped = view.cut.planeFlipped;
            cut.planeOffset = 0.0;
            cut.planeOffset = glm::dot(view.planePoint - scan.viewCenter, getPlaneNormal(cut, axes));
        }
        return cut;
    }

    bool isViewOf(const SharedView &view, const ScanFacts &scan, bool sameAddress)
    {
        return !view.hasCamera || (glm::length(view.eye - scan.viewCenter) <= FARTHEST * scan.viewRadius &&
                                   glm::length(view.center - scan.viewCenter) <= (sameAddress ? FARTHEST : FARTHEST_CENTER) * scan.viewRadius);
    }
}
