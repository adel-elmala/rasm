// clang-format off
#pragma once

// What each target reads its own way: the 64-bit GPU reference GpuPtr<T>, the draw and instance index, and the bindless
// textures (docs/guides/portable-gpu-references.html, development plan phase 6). A CPU struct holds a reference as a
// uint64_t on every target; only the meaning of its bits changes:
//
//   SPIR-V   a buffer device address. GpuPtr<T> is T*, so the code is the same as with pointers.
//   DXIL     bits 63..32: the buffer's raw SRV in the descriptor heap, its raw UAV right after it; bits 31..0: a byte offset.
//   WGSL     a storage pool and a byte offset (phase 6, PR 10).
//
// Shaders read a reference only in the forms every target has: (*p).field, p[i], p + n, isNull(p), notNull(p) and the
// atomic functions below. 0 is null, and adding to a reference adds to its offset.
//
// On DXIL loads, stores and atomics all go through the buffer's raw UAV, so a load sees what the same dispatch or draw
// wrote before it (the same thread, or other threads before a barrier), as on SPIR-V. NVIDIA's D3D12 driver also runs a
// raw UAV's loads faster than the raw SRV's in a loop whose loads depend on each other: example 11's light loop took
// 3 times as long through the SRV (P39). The SRV stays at the reference's index, the UAV right after it. The view's
// scene data, which every thread reads alike, is a constant buffer instead (core.slang's (*scene)).
//
// A store to one field, or an atomic on one, goes through storeField and the atomic*Field forms below: DXIL has no
// reference to a field. On it Slang 2026.2 makes p[i].field = v a load and a store of the whole element (a store another
// thread made to the element in between is lost), stops with an internal error on p[i].array[j] = v, and (*p).field is
// no l-value. Each form takes the field's name, for SPIR-V, and its byte offset in the struct, for DXIL: a *_OFFSET
// constant beside the struct.
//
// An element of an array in a struct, at an index that is not a constant, is loadArrayField(p, field, offset, index,
// Type). On DXIL (*p).array[i] loads the whole struct, array and all, into a local array and indexes that: DXC keeps
// it in scratch memory, which a pixel shader then fills on every pixel (SceneData::shadowMaps: 1 KiB). loadArrayField
// loads the one element. SPIR-V reads it through the pointer either way: (*p).array[i], the same code. The same element
// of an array in element e of p, p[e].array[i], is loadElementArrayField(p, e, field, offset, i, Type).

#if defined(RASM_DXIL)

RWByteAddressBuffer getBuffer(uint64_t bits)
{
    return *DescriptorHandle<RWByteAddressBuffer>(uint2(uint(bits >> 32) + 1, 0));
}

struct GpuPtr<T>
{
    uint64_t    bits;

    __subscript(uint index) -> T
    {
        [ForceInline] get   { return getBuffer(bits).Load<T>(uint(bits) + index * sizeof(T)); }
        [nonmutating] set   { getBuffer(bits).Store<T>(uint(bits) + index * sizeof(T), newValue); }
    }
}

[ForceInline] __generic<T> __prefix T operator*(GpuPtr<T> p)    { return p[0]; }
__generic<T> GpuPtr<T> operator+(GpuPtr<T> p, uint count)       { GpuPtr<T> result = { p.bits + count * sizeof(T) }; return result; }
__generic<T> GpuPtr<T> operator+(GpuPtr<T> p, int count)        { GpuPtr<T> result = { p.bits + uint64_t(int64_t(count) * sizeof(T)) }; return result; }
__generic<T> bool isNull(GpuPtr<T> p)                           { return p.bits == 0; }
__generic<T> bool notNull(GpuPtr<T> p)                          { return p.bits != 0; }

uint getWordOffset(GpuPtr<uint> p, uint index)
{
    return uint(p.bits) + index * 4;
}

void atomicAdd(GpuPtr<uint> p, uint index, uint value)                          { getBuffer(p.bits).InterlockedAdd(getWordOffset(p, index), value); }
void atomicAdd(GpuPtr<uint> p, uint index, uint value, out uint original)       { getBuffer(p.bits).InterlockedAdd(getWordOffset(p, index), value, original); }
void atomicMin(GpuPtr<uint> p, uint index, uint value)                          { getBuffer(p.bits).InterlockedMin(getWordOffset(p, index), value); }
void atomicMin(GpuPtr<uint> p, uint index, uint value, out uint original)       { getBuffer(p.bits).InterlockedMin(getWordOffset(p, index), value, original); }
void atomicMax(GpuPtr<uint> p, uint index, uint value)                          { getBuffer(p.bits).InterlockedMax(getWordOffset(p, index), value); }
void atomicMax(GpuPtr<uint> p, uint index, uint value, out uint original)       { getBuffer(p.bits).InterlockedMax(getWordOffset(p, index), value, original); }
void atomicCompareExchange(GpuPtr<uint> p, uint index, uint compare, uint value, out uint original)
{
    getBuffer(p.bits).InterlockedCompareExchange(getWordOffset(p, index), compare, value, original);
}
void atomicMax(GpuPtr<uint64_t> p, uint index, uint64_t value)                  { getBuffer(p.bits).InterlockedMax64(uint(p.bits) + index * 8, value); }

#define storeField(p, field, offset, value)                     getBuffer((p).bits).Store(uint((p).bits) + (offset), value)
#define atomicAddField(p, field, offset, ...)                   getBuffer((p).bits).InterlockedAdd(uint((p).bits) + (offset), __VA_ARGS__)
#define atomicMinField(p, field, offset, ...)                   getBuffer((p).bits).InterlockedMin(uint((p).bits) + (offset), __VA_ARGS__)
#define atomicMaxField(p, field, offset, ...)                   getBuffer((p).bits).InterlockedMax(uint((p).bits) + (offset), __VA_ARGS__)
#define atomicCompareExchangeField(p, field, offset, ...)       getBuffer((p).bits).InterlockedCompareExchange(uint((p).bits) + (offset), __VA_ARGS__)
#define atomicAddElementField(p, index, field, offset, ...)     atomicAddField((p) + (index), field, offset, __VA_ARGS__)
#define loadArrayField(p, field, offset, index, Type)           getBuffer((p).bits).Load<Type>(uint((p).bits) + (offset) + (index) * sizeof(Type))
#define loadElementArrayField(p, element, field, offset, index, Type)   loadArrayField((p) + (element), field, offset, index, Type)

// Unrolls a small loop whose counter indexes a vector or a local array: DXC leaves such a loop rolled, and keeps the
// vector in scratch memory to index it (the PCF's weights in lib/shadow.slang). SPIR-V indexes a vector directly.
#define DXIL_UNROLL                                             [unroll]

// Two words of padding in push constants. DXIL's push constants are a constant buffer, which puts each element of an
// array in a 16-byte row of its own, so there they are a uint2.
typealias PushConstantPadding2 = uint2;

// The ExecuteIndirect command's two root constants: the draw's index in its call and its first instance.
struct DrawConstants
{
    uint        drawIndex;
    uint        firstInstance;
};

ConstantBuffer<DrawConstants> gDrawConstants : register(b1);

uint getCallDrawIndex()                 { return gDrawConstants.drawIndex; }
uint getInstanceIndex(uint instanceId)  { return gDrawConstants.firstInstance + instanceId; }

// A sampled texture is a texture and a sampler of its own, not a Sampler2D: Slang 2026.2 passes a Sampler2D's sampler to
// GetDimensions and Load, which take none, and DXC refuses them. These have the methods the shaders call.
struct BindlessTexture
{
    Texture2D<float4>   texture;
    SamplerState        sampler;

    float4 Sample(float2 uv)                                                        { return texture.Sample(sampler, uv); }
    float4 SampleBias(float2 uv, float bias)                                        { return texture.SampleBias(sampler, uv, bias); }
    float4 SampleGrad(float2 uv, float2 dx, float2 dy)                              { return texture.SampleGrad(sampler, uv, dx, dy); }
    float4 SampleLevel(float2 uv, float lod)                                        { return texture.SampleLevel(sampler, uv, lod); }
    float4 Gather(float2 uv)                                                        { return texture.Gather(sampler, uv); }
    float4 Load(int3 location)                                                      { return texture.Load(location); }
    void GetDimensions(out uint width, out uint height)                             { texture.GetDimensions(width, height); }
};

struct BindlessCubeTexture
{
    TextureCube<float4> texture;
    SamplerState        sampler;

    float4 SampleLevel(float3 direction, float lod)                                 { return texture.SampleLevel(sampler, direction, lod); }
    float4 Gather(float3 direction)                                                 { return texture.Gather(sampler, direction); }
    void GetDimensions(out uint width, out uint height)                             { texture.GetDimensions(width, height); }
    void GetDimensions(uint mip, out uint width, out uint height, out uint levels)  { texture.GetDimensions(mip, width, height, levels); }
};

// A texture whose index may differ between neighbouring threads (a decal's, a particle emitter's): both heap indices
// are marked non-uniform. NonUniformResourceIndex around the whole index does not reach them through the split below.
BindlessTexture getTextureNonUniform(uint index)
{
    BindlessTexture result = { *DescriptorHandle<Texture2D<float4>>(uint2(NonUniformResourceIndex(index & 0xFFFF), 0)),
                               *DescriptorHandle<SamplerState>(uint2(NonUniformResourceIndex(index >> 16), 0)) };
    return result;
}

// A sampled texture's index holds its sampler's in the high 16 bits. A multisampled texture is read with Load, with no
// sampler, so callers keep it in a var: Sampler2DMS on SPIR-V, Texture2DMS here. A mesh pipeline's pixel shader
// (RASM_MESH_PIXELS) takes every texture as non-uniform: a wave of it may shade the meshlets of several draws, so
// several materials (B44).
BindlessTexture getTexture(uint index)
{
#if defined(RASM_MESH_PIXELS)
    return getTextureNonUniform(index);
#else
    BindlessTexture result = { *DescriptorHandle<Texture2D<float4>>(uint2(index & 0xFFFF, 0)), *DescriptorHandle<SamplerState>(uint2(index >> 16, 0)) };
    return result;
#endif
}

BindlessCubeTexture getCubeTexture(uint index)
{
    BindlessCubeTexture result = { *DescriptorHandle<TextureCube<float4>>(uint2(index & 0xFFFF, 0)), *DescriptorHandle<SamplerState>(uint2(index >> 16, 0)) };
    return result;
}

Texture2DMS<float4> getMsTexture(uint index)        { return *DescriptorHandle<Texture2DMS<float4>>(uint2(index & 0xFFFF, 0)); }
Texture2DMS<float> getMsDepthTexture(uint index)    { return *DescriptorHandle<Texture2DMS<float>>(uint2(index & 0xFFFF, 0)); }

// The storage images come after the textures' slots in the heap: MAX_BINDLESS_TEXTURES (rasm/types.h) is the first.
static const uint STORAGE_IMAGE_HEAP_BASE = 65536;

RWTexture2DArray<float4> getStorageImage(uint index) { return *DescriptorHandle<RWTexture2DArray<float4>>(uint2(STORAGE_IMAGE_HEAP_BASE + index, 0)); }

#elif defined(RASM_WGSL)

// A first cut of PR 10's tier B (development plan, phase 6, "WebGPU (tier B)"), which PR 9's spike compiles every shader
// with (tools/wgsl_check.py); the WebGPU device binds none of it yet. WGSL has no 64-bit integers: the reference is two
// words, the C++ uint64_t's low one a byte offset (x), its high one a storage pool's slot (y). The pools are POOL_COUNT buffers in group 0 after the push constants, read as
// words (array<u32>) with Slang's Load<T>, which keeps C++'s scalar layout where WGSL's own structs align a vec3 to 16
// bytes. WGSL has no Interlocked* functions on such words, and WebGPU refuses a second, atomic view of a written
// binding, so atomics reach their words through a pool of their own, bound only as atomic<u32>. 0 is null here too: pool
// 0 never hands out its first bytes.

static const uint POOL_COUNT = 6;

[[vk::binding(1, 0)]] RWByteAddressBuffer gPool0;
[[vk::binding(2, 0)]] RWByteAddressBuffer gPool1;
[[vk::binding(3, 0)]] RWByteAddressBuffer gPool2;
[[vk::binding(4, 0)]] RWByteAddressBuffer gPool3;
[[vk::binding(5, 0)]] RWByteAddressBuffer gPool4;
[[vk::binding(6, 0)]] RWByteAddressBuffer gPool5;
[[vk::binding(7, 0)]] RWStructuredBuffer<Atomic<uint>> gAtomicPool;

struct GpuPtr<T>
{
    uint2       bits;

    __subscript(uint index) -> T
    {
        [ForceInline] get
        {
            const uint offset = bits.x + index * sizeof(T);
            switch (bits.y)
            {
            case 0:     return gPool0.Load<T>(offset);
            case 1:     return gPool1.Load<T>(offset);
            case 2:     return gPool2.Load<T>(offset);
            case 3:     return gPool3.Load<T>(offset);
            case 4:     return gPool4.Load<T>(offset);
            default:    return gPool5.Load<T>(offset);
            }
        }
        [nonmutating] set
        {
            const uint offset = bits.x + index * sizeof(T);
            switch (bits.y)
            {
            case 0:     gPool0.Store<T>(offset, newValue); break;
            case 1:     gPool1.Store<T>(offset, newValue); break;
            case 2:     gPool2.Store<T>(offset, newValue); break;
            case 3:     gPool3.Store<T>(offset, newValue); break;
            case 4:     gPool4.Store<T>(offset, newValue); break;
            default:    gPool5.Store<T>(offset, newValue); break;
            }
        }
    }

    // A value of type V at a byte offset from the reference, for storeField and loadArrayField.
    __generic<V> void storeAt(uint offset, V value)             { GpuPtr<V> at = { uint2(bits.x + offset, bits.y) }; at[0] = value; }
    __generic<V> V loadAt(uint offset, uint index)              { GpuPtr<V> at = { uint2(bits.x + offset, bits.y) }; return at[index]; }
}

[ForceInline] __generic<T> __prefix T operator*(GpuPtr<T> p)    { return p[0]; }
__generic<T> GpuPtr<T> operator+(GpuPtr<T> p, uint count)       { GpuPtr<T> result = { uint2(p.bits.x + count * sizeof(T), p.bits.y) }; return result; }
__generic<T> GpuPtr<T> operator+(GpuPtr<T> p, int count)        { GpuPtr<T> result = { uint2(p.bits.x + uint(count * int(sizeof(T))), p.bits.y) }; return result; }
__generic<T> bool isNull(GpuPtr<T> p)                           { return all(p.bits == 0); }
__generic<T> bool notNull(GpuPtr<T> p)                          { return any(p.bits != 0); }

uint getAtomicWord(GpuPtr<uint> p, uint index)                  { return (p.bits.x + index * 4) / 4; }

void atomicAdd(GpuPtr<uint> p, uint index, uint value)                          { gAtomicPool[getAtomicWord(p, index)].add(value); }
void atomicAdd(GpuPtr<uint> p, uint index, uint value, out uint original)       { original = gAtomicPool[getAtomicWord(p, index)].add(value); }
void atomicMin(GpuPtr<uint> p, uint index, uint value)                          { gAtomicPool[getAtomicWord(p, index)].min(value); }
void atomicMin(GpuPtr<uint> p, uint index, uint value, out uint original)       { original = gAtomicPool[getAtomicWord(p, index)].min(value); }
void atomicMax(GpuPtr<uint> p, uint index, uint value)                          { gAtomicPool[getAtomicWord(p, index)].max(value); }
void atomicMax(GpuPtr<uint> p, uint index, uint value, out uint original)       { original = gAtomicPool[getAtomicWord(p, index)].max(value); }
void atomicCompareExchange(GpuPtr<uint> p, uint index, uint compare, uint value, out uint original)
{
    original = gAtomicPool[getAtomicWord(p, index)].compareExchange(compare, value);
}

void atomicAddWord(uint word, uint value)                                       { gAtomicPool[word].add(value); }
void atomicAddWord(uint word, uint value, out uint original)                    { original = gAtomicPool[word].add(value); }
void atomicMinWord(uint word, uint value)                                       { gAtomicPool[word].min(value); }
void atomicMinWord(uint word, uint value, out uint original)                    { original = gAtomicPool[word].min(value); }
void atomicMaxWord(uint word, uint value)                                       { gAtomicPool[word].max(value); }
void atomicMaxWord(uint word, uint value, out uint original)                    { original = gAtomicPool[word].max(value); }
void atomicCompareExchangeWord(uint word, uint compare, uint value, out uint original) { original = gAtomicPool[word].compareExchange(compare, value); }

#define storeField(p, field, offset, value)                     (p).storeAt(offset, value)
#define atomicAddField(p, field, offset, ...)                   atomicAddWord(((p).bits.x + (offset)) / 4, __VA_ARGS__)
#define atomicMinField(p, field, offset, ...)                   atomicMinWord(((p).bits.x + (offset)) / 4, __VA_ARGS__)
#define atomicMaxField(p, field, offset, ...)                   atomicMaxWord(((p).bits.x + (offset)) / 4, __VA_ARGS__)
#define atomicCompareExchangeField(p, field, offset, ...)       atomicCompareExchangeWord(((p).bits.x + (offset)) / 4, __VA_ARGS__)
#define atomicAddElementField(p, index, field, offset, ...)     atomicAddField((p) + (index), field, offset, __VA_ARGS__)
#define loadArrayField(p, field, offset, index, Type)           (p).loadAt<Type>(offset, index)
#define loadElementArrayField(p, element, field, offset, index, Type)   loadArrayField((p) + (element), field, offset, index, Type)

#define DXIL_UNROLL

// WGSL's uniforms, like DXIL's constant buffers, put each array element in a 16-byte row.
typealias PushConstantPadding2 = uint2;

// A draw's index in its call, from a per-draw uniform (PR 11's per-draw indirect). WGSL's instance_index counts from the
// draw's first instance already.
struct DrawConstants
{
    uint        drawIndex;
    uint        firstInstance;
};

[[vk::binding(0, 3)]] ConstantBuffer<DrawConstants> gDrawConstants;

uint getCallDrawIndex()                 { return gDrawConstants.drawIndex; }
uint getInstanceIndex(uint instanceId)  { return instanceId; }

// Core WGSL has no arrays of textures: a pass's textures and a material's are bind groups of a few slots (group 1: the
// pass's, group 2: the material's 5), and an index names a slot.
struct BindlessTexture
{
    Texture2D<float4>   texture;
    SamplerState        sampler;

    float4 Sample(float2 uv)                                                        { return texture.Sample(sampler, uv); }
    float4 SampleBias(float2 uv, float bias)                                        { return texture.SampleBias(sampler, uv, bias); }
    float4 SampleGrad(float2 uv, float2 dx, float2 dy)                              { return texture.SampleGrad(sampler, uv, dx, dy); }
    float4 SampleLevel(float2 uv, float lod)                                        { return texture.SampleLevel(sampler, uv, lod); }
    float4 Gather(float2 uv)                                                        { return texture.Gather(sampler, uv); }
    float4 Load(int3 location)                                                      { return texture.Load(location); }
    void GetDimensions(out uint width, out uint height)                             { texture.GetDimensions(width, height); }
};

struct BindlessCubeTexture
{
    TextureCube<float4> texture;
    SamplerState        sampler;

    float4 SampleLevel(float3 direction, float lod)                                 { return texture.SampleLevel(sampler, direction, lod); }
    float4 Gather(float3 direction)                                                 { return texture.Gather(sampler, direction); }
    void GetDimensions(out uint width, out uint height)                             { texture.GetDimensions(width, height); }
    void GetDimensions(uint mip, out uint width, out uint height, out uint levels)  { texture.GetDimensions(mip, width, height, levels); }
};

[[vk::binding(0, 1)]] Texture2D<float4>         gPassTexture0;
[[vk::binding(1, 1)]] Texture2D<float4>         gPassTexture1;
[[vk::binding(2, 1)]] TextureCube<float4>       gPassCubeTexture;
[[vk::binding(3, 1)]] Texture2DMS<float4>       gPassMsTexture;
[[vk::binding(4, 1)]] Texture2DMS<float>        gPassMsDepthTexture;
[[vk::binding(5, 1)]] [format("rgba16f")] RWTexture2DArray<float4> gPassStorageImage;
[[vk::binding(6, 1)]] SamplerState              gPassSampler;
[[vk::binding(0, 2)]] Texture2D<float4>         gMaterialTexture0;
[[vk::binding(1, 2)]] Texture2D<float4>         gMaterialTexture1;
[[vk::binding(2, 2)]] Texture2D<float4>         gMaterialTexture2;
[[vk::binding(3, 2)]] Texture2D<float4>         gMaterialTexture3;
[[vk::binding(4, 2)]] Texture2D<float4>         gMaterialTexture4;
[[vk::binding(5, 2)]] SamplerState              gMaterialSampler;

Texture2D<float4> getSlotTexture(uint slot)
{
    switch (slot)
    {
    case 0:     return gMaterialTexture0;
    case 1:     return gMaterialTexture1;
    case 2:     return gMaterialTexture2;
    case 3:     return gMaterialTexture3;
    case 4:     return gMaterialTexture4;
    case 5:     return gPassTexture0;
    default:    return gPassTexture1;
    }
}

BindlessTexture getTexture(uint index)
{
    const uint slot = index & 7;
    BindlessTexture result = { getSlotTexture(slot), slot >= 5 ? gPassSampler : gMaterialSampler };
    return result;
}

BindlessTexture getTextureNonUniform(uint index)    { return getTexture(index); }
BindlessCubeTexture getCubeTexture(uint index)      { BindlessCubeTexture result = { gPassCubeTexture, gPassSampler }; return result; }
Texture2DMS<float4> getMsTexture(uint index)        { return gPassMsTexture; }
Texture2DMS<float> getMsDepthTexture(uint index)    { return gPassMsDepthTexture; }
RWTexture2DArray<float4> getStorageImage(uint index) { return gPassStorageImage; }

#else

typealias GpuPtr<T> = T*;

[ForceInline] __generic<T> bool isNull(GpuPtr<T> p)   { return p == nullptr; }
[ForceInline] __generic<T> bool notNull(GpuPtr<T> p)  { return p != nullptr; }

// HLSL's Interlocked functions on p[index], with their other arguments after index: the value (compare and value for
// atomicCompareExchange), then the out variable for the original value, if any.
#define atomicAdd(p, index, ...)                InterlockedAdd((p)[index], __VA_ARGS__)
#define atomicMin(p, index, ...)                InterlockedMin((p)[index], __VA_ARGS__)
#define atomicMax(p, index, ...)                InterlockedMax((p)[index], __VA_ARGS__)
#define atomicCompareExchange(p, index, ...)    InterlockedCompareExchange((p)[index], __VA_ARGS__)

#define storeField(p, field, offset, value)                     ((*(p)).field = (value))
#define atomicAddField(p, field, offset, ...)                   InterlockedAdd((*(p)).field, __VA_ARGS__)
#define atomicMinField(p, field, offset, ...)                   InterlockedMin((*(p)).field, __VA_ARGS__)
#define atomicMaxField(p, field, offset, ...)                   InterlockedMax((*(p)).field, __VA_ARGS__)
#define atomicCompareExchangeField(p, field, offset, ...)       InterlockedCompareExchange((*(p)).field, __VA_ARGS__)
#define atomicAddElementField(p, index, field, offset, ...)     InterlockedAdd((p)[index].field, __VA_ARGS__)
#define loadArrayField(p, field, offset, index, Type)           ((*(p)).field[index])
#define loadElementArrayField(p, element, field, offset, index, Type)   ((p)[element].field[index])

#define DXIL_UNROLL

typealias PushConstantPadding2 = uint[2];

// The draw's index in its indirect call: Vulkan's DrawIndex.
uint getCallDrawIndex()
{
    return spirv_asm
    {
        OpExtension "SPV_KHR_shader_draw_parameters";
        OpCapability DrawParameters;
        result:$$uint = OpLoad builtin(DrawIndex:uint);
    };
}

// InstanceIndex has the draw's firstInstance in it, which Slang's SV_InstanceID (instanceId, DXIL's) leaves out.
uint getInstanceIndex(uint instanceId)
{
    return spirv_asm
    {
        result:$$uint = OpLoad builtin(InstanceIndex:uint);
    };
}

// The bindless arrays: every sampled texture at binding 0, viewed as each kind, and the storage images at binding 1.
[[vk::binding(0, 0)]]
Sampler2D gTextures[];

[[vk::binding(0, 0)]]
SamplerCube gCubeTextures[];

[[vk::binding(0, 0)]]
Sampler2DMS<float4> gMsTextures[];

[[vk::binding(0, 0)]]
Sampler2DMS<float> gMsDepthTextures[];

[[vk::binding(1, 0)]]
[format("rgba16f")]
RWTexture2DArray<float4> gStorageImages[];

// The types a texture of getTexture and getCubeTexture has, for the functions that take one.
typealias BindlessTexture = Sampler2D;
typealias BindlessCubeTexture = SamplerCube;

Sampler2D getTextureNonUniform(uint index)          { return gTextures[NonUniformResourceIndex(index)]; }
#if defined(RASM_MESH_PIXELS)
Sampler2D getTexture(uint index)                    { return getTextureNonUniform(index); }
#else
Sampler2D getTexture(uint index)                    { return gTextures[index]; }
#endif
SamplerCube getCubeTexture(uint index)              { return gCubeTextures[index]; }
Sampler2DMS<float4> getMsTexture(uint index)        { return gMsTextures[index]; }
Sampler2DMS<float> getMsDepthTexture(uint index)    { return gMsDepthTextures[index]; }
RWTexture2DArray<float4> getStorageImage(uint index) { return gStorageImages[index]; }

#endif
// clang-format on
