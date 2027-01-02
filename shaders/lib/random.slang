// clang-format off
#pragma once

// Random numbers from a hash, so the same inputs give the same numbers on every run and every GPU: no state, no
// atomics. pcgHash is the PCG-RXS-M-XS 32-bit hash (Jarzynski and Olano 2020, "Hash Functions for GPU Rendering").

uint pcgHash(uint value)
{
    uint state  = value * 747796405u + 2891336453u;
    uint word   = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// A hash of three words: a seed, an index and a stream, so each use of one index draws its own number.
uint hash3(uint seed, uint index, uint stream)
{
    return pcgHash(seed ^ pcgHash(index ^ pcgHash(stream)));
}

// [0, 1) from the hash's top 24 bits, which a float holds exactly.
float toUnitFloat(uint hash)
{
    return float(hash >> 8) * (1.0 / 16777216.0);
}

float getRandom(uint seed, uint index, uint stream)
{
    return toUnitFloat(hash3(seed, index, stream));
}

// A unit vector, even over the sphere.
float3 getRandomDirection(uint seed, uint index, uint stream)
{
    float z     = getRandom(seed, index, stream) * 2.0 - 1.0;
    float phi   = getRandom(seed, index, stream + 1) * 6.28318531;
    float r     = sqrt(max(0.0, 1.0 - z * z));
    return float3(r * cos(phi), r * sin(phi), z);
}

// Value noise of one lattice point in [-1, 1].
float getLatticeValue(int3 cell, uint field)
{
    uint hash   = pcgHash(uint(cell.x) ^ pcgHash(uint(cell.y) ^ pcgHash(uint(cell.z) ^ pcgHash(field))));
    return toUnitFloat(hash) * 2.0 - 1.0;
}

// Value noise and its gradient at p: the 8 corners of p's cell blended by a quintic, whose slope is 0 at the corners,
// so the gradient has no seams.
float4 getValueNoise(float3 p, uint field)
{
    float3 floored  = floor(p);
    int3 cell       = int3(floored);
    float3 f        = p - floored;
    float3 u        = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float3 du       = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    float a = getLatticeValue(cell + int3(0, 0, 0), field);
    float b = getLatticeValue(cell + int3(1, 0, 0), field);
    float c = getLatticeValue(cell + int3(0, 1, 0), field);
    float d = getLatticeValue(cell + int3(1, 1, 0), field);
    float e = getLatticeValue(cell + int3(0, 0, 1), field);
    float g = getLatticeValue(cell + int3(1, 0, 1), field);
    float h = getLatticeValue(cell + int3(0, 1, 1), field);
    float k = getLatticeValue(cell + int3(1, 1, 1), field);
    float k1 = b - a;
    float k2 = c - a;
    float k3 = e - a;
    float k4 = a - b - c + d;
    float k5 = a - c - e + h;
    float k6 = a - b - e + g;
    float k7 = -a + b + c - d + e - g - h + k;
    float value = a + k1 * u.x + k2 * u.y + k3 * u.z + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x + k7 * u.x * u.y * u.z;
    float3 gradient = du * float3(k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z,
                                  k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x,
                                  k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y);
    return float4(gradient, value);
}

// Curl noise (Bridson et al. 2007): the curl of three noise fields, a flow with no sources or sinks. Particles that
// moved with it would never bunch up. As a force, which it is here, it makes them swirl, and they follow it roughly.
float3 getCurlNoise(float3 p, uint seed)
{
    float3 a = getValueNoise(p, seed * 3u + 0u).xyz;
    float3 b = getValueNoise(p + float3(31.4, 17.9, 5.3), seed * 3u + 1u).xyz;
    float3 c = getValueNoise(p + float3(-11.7, 43.1, 27.2), seed * 3u + 2u).xyz;
    return float3(c.y - b.z, a.z - c.x, b.x - a.y);
}

// clang-format on
