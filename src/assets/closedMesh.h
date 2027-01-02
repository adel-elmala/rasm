// clang-format off
#pragma once

#include "assets/meshData.h"

namespace rasm
{

    // Whether the triangles of every LOD close a volume: each edge is used as often in one direction as in the other, by
    // position, so a seam of normals or UVs does not open it. Only such a mesh has an inside for a section to fill.
    bool        isClosedMesh(const ObjRaw& raw);

}
// clang-format on
