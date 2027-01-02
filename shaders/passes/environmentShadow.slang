// clang-format off
#include "core.slang"
#include "environmentShadow.slang"

// The shadows in the environment's light (src/renderer/environmentShadow.cpp). Each frame draws the scene's depth from
// one of ENVIRONMENT_DIRECTIONS directions, and this pass asks of every cell of the grid whether it sees the surroundings
// there. A cell keeps the answers, a bit per direction, so after as many frames it knows its whole sphere. In between, the
// directions it has asked stand for all of them.

static const uint   ENVIRONMENT_DIRECTIONS  = 64;       // Must match src/renderer/environmentShadow.h.
static const float  OPEN_PRIOR              = 2.0;      // open directions a new cell starts with, so its first answers count less

// Of 32 directions from first, those with a bit set: xyz is their sum, w their number.
float4 sumDirections(GpuPtr<float4> directions, uint bits, uint first)
{
    float4 sum = float4(0.0);
    while (bits != 0)
    {
        uint bit = firstbitlow(bits);
        bits    &= bits - 1;
        sum     += float4(directions[first + bit].xyz, 1.0);
    }
    return sum;
}

[shader("compute")]
[numthreads(4, 4, 4)]
void cellsMain(uint3 id : SV_DispatchThreadID)
{
    GpuPtr<EnvironmentGrid> grid = (*pc.scene).environmentGridPtr;
    int3 cell           = (*grid).firstCell + int3(id);
    uint index          = getEnvironmentCellIndex(cell);
    float3 position     = (*grid).corner + (float3(id) + 0.5) * (*grid).cellSize;

    // xy: the directions that are open, zw: those asked. A cell that was not in the grid a frame ago has asked none.
    int3 before         = cell - (*grid).previousFirstCell;
    bool entered        = any(before < int3(0)) || any(before >= int3(ENVIRONMENT_GRID_CELLS));
    GpuPtr<uint4> answers = (*grid).answers;
    uint4 answer        = entered ? uint4(0) : answers[index];

    float2 texel        = float2(dot((*grid).mapX, float4(position, 1.0)), dot((*grid).mapY, float4(position, 1.0)));
    float depth         = dot((*grid).mapDepth, float4(position, 1.0));
    bool open           = getTexture((*grid).map).Load(int3(int2(texel), 0)).r <= depth;
    uint direction      = (*grid).direction;
    uint2 bit           = direction < 32 ? uint2(1u << direction, 0) : uint2(0, 1u << (direction - 32));
    uint4 updated       = uint4(open ? answer.xy | bit : answer.xy & ~bit, answer.zw | bit);
    if (!entered && all(updated == answer))
        return;
    answers[index]      = updated;

    GpuPtr<float4> directions = (*grid).directions;
    float4 openSum      = sumDirections(directions, updated.x, 0) + sumDirections(directions, updated.y, 32);
    float4 askedSum     = sumDirections(directions, updated.z, 0) + sumDirections(directions, updated.w, 32);
    // The mean direction of what is open, without the part that only says which directions were asked.
    float3 lean         = openSum.xyz - askedSum.xyz * (openSum.w / askedSum.w);
    float prior         = OPEN_PRIOR * (1.0 - askedSum.w / float(ENVIRONMENT_DIRECTIONS));
    GpuPtr<uint32_t> cells = (*grid).cells;
    cells[index]        = packOpenness(float4(openSum.w + prior, lean) / (askedSum.w + prior));
}
// clang-format on
