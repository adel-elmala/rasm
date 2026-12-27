// clang-format off
#pragma once

#include "scan.h"

#include "rasm/clipPlanes.h"

#include "glm/glm.hpp"

namespace viewer
{

    // Which way the scan lies: offsets from its view's middle, along these.
    struct ScanAxes
    {
        glm::dvec3                          east            = glm::dvec3(1.0, 0.0, 0.0);
        glm::dvec3                          north           = glm::dvec3(0.0, 1.0, 0.0);
        glm::dvec3                          up              = glm::dvec3(0.0, 0.0, 1.0);
    };

    // What the user cuts away: everything outside a box that stands upright, everything on one side of a plane, or both.
    // Lengths are in the file's unit, angles in degrees, clockwise seen from above.
    struct Cut
    {
        bool                                box             = false;
        glm::dvec3                          boxCenter       = glm::dvec3(0.0);  // from the scan's middle: east, north, up
        glm::dvec3                          boxHalfSize     = glm::dvec3(1.0);  // along the box's own axes
        float                               boxTurn         = 0.0f;
        bool                                plane           = false;
        double                              planeOffset     = 0.0;              // from the scan's middle, toward the side that is kept
        float                               planeTurn       = 0.0f;             // 0 keeps the north side
        float                               planeTilt       = 0.0f;             // 0 is a wall, 90 a ceiling: what is over it goes
        bool                                planeFlipped    = false;            // keeps the other side
    };

    // Nothing is cut yet: the box is around the middle half of the scan, the plane goes through its middle.
    Cut                                     makeCut(const ScanFacts& scan);

    ScanAxes                                getScanAxes(const ScanFacts& scan);
    ScanAxes                                getBoxAxes(const Cut& cut, const ScanAxes& scan);
    glm::dvec3                              getBoxCenter(const Cut& cut, const ScanFacts& scan);        // in the world
    glm::dvec3                              getPlaneNormal(const Cut& cut, const ScanAxes& scan);       // toward the kept side
    glm::dvec3                              getPlaneCenter(const Cut& cut, const ScanFacts& scan);      // the plane's point nearest the scan's middle

    // Moves one of the box's sides out by a distance (in, below 0): axis 0 to 2 of getBoxAxes, side -1 or 1. The other
    // side stays, and the box keeps some size.
    void                                    moveBoxSide(Cut& cut, int axis, double side, double distance, double smallest);

    // For the camera (rasm::Engine::setCameraClipPlanes).
    rasm::ClipPlanes                        getClipPlanes(const Cut& cut, const ScanFacts& scan);
    // Nothing of this sphere is kept.
    bool                                    isCutAway(const rasm::ClipPlanes& planes, const glm::dvec3& center, double radius);

}
// clang-format on
