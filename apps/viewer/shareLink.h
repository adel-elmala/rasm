// clang-format off
#pragma once

#include "cut.h"
#include "measure.h"
#include "scan.h"
#include "scanColors.h"

#include "glm/glm.hpp"

#include <string>
#include <vector>

namespace viewer
{

    // What a link to the viewer's page opens: a scan as someone sees it. Positions are the file's, so they mean the same
    // for every copy of it.
    struct SharedView
    {
        std::string                         scan;                               // its web address, empty for a file on the sender's computer
        std::string                         file;                               // that file's name
        bool                                hasCamera       = false;
        glm::dvec3                          eye             = glm::dvec3(0.0);
        glm::dvec3                          center          = glm::dvec3(0.0);  // what the camera turns around, in the middle of the picture
        ColorMode                           color           = ColorMode::COUNT; // COUNT: not said
        Cut                                 cut;                                // without its two places, which count from the scan's middle:
        glm::dvec3                          boxCenter       = glm::dvec3(0.0);
        glm::dvec3                          planePoint      = glm::dvec3(0.0);  // any point on it
        std::vector<Measurement>            measurements;
        int                                 utmZone         = 0;                // the user's choice for a file without a system, 0 for none
        bool                                utmSouth        = false;
        bool                                map             = true;
        bool                                terrain         = true;
    };

    // The page for everyone.
    constexpr const char*                   VIEWER_PAGE     = "https://adel-elmala.github.io/rasm/live/rasm_viewer.html";
    // A longer one may not survive a mail or a chat.
    constexpr size_t                        MAX_LINK_LENGTH = 8000;

    // The page's address and the view behind a #, which a browser keeps to itself: the page's server does not see it.
    std::string                             writeLink(const std::string& page, const SharedView& view);
    // Whether a text is the address of a viewer's page, and not of a scan.
    bool                                    isViewerLink(const std::string& text);
    // What it says, after its ? (?scan=<address>) and its #. A part that makes no sense is left out, and all of a link
    // longer than MAX_LINK_LENGTH: anyone can have written it.
    SharedView                              readLink(const std::string& link);

    // The cut's places in the file's coordinates, and back.
    void                                    shareCut(const Cut& cut, const ScanFacts& scan, SharedView& view);
    Cut                                     getSharedCut(const SharedView& view, const ScanFacts& scan);
    // False for a view that looks at a place far from the scan: it is of another one. sameAddress: the link names this
    // scan, whose view can be of the map far around it.
    bool                                    isViewOf(const SharedView& view, const ScanFacts& scan, bool sameAddress);

}
// clang-format on
