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
// On DXIL a load reads the buffer through its SRV, which need not see what the same dispatch or draw wrote through the
// UAV: a load of data that this dispatch wrote (the same thread before, or other threads before a barrier) is
// loadWritten(p, i), which reads through the UAV. Data an earlier dispatch wrote, past a barrier, is read with p[i].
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
// loads the one element. SPIR-V reads it through the pointer either way: (*p).array[i], the same code.

#if defined(RASM_DXIL)

ByteAddressBuffer getReadBuffer(uint64_t bits)
{
    return *DescriptorHandle<ByteAddressBuffer>(uint2(uint(bits >> 32), 0));
}

RWByteAddressBuffer getWriteBuffer(uint64_t bits)
{
    return *DescriptorHandle<RWByteAddressBuffer>(uint2(uint(bits >> 32) + 1, 0));
}

struct GpuPtr<T>
{
    uint64_t    bits;

    __subscript(uint index) -> T
    {
        [ForceInline] get   { return getReadBuffer(bits).Load<T>(uint(bits) + index * sizeof(T)); }
        [nonmutating] set   { getWriteBuffer(bits).Store<T>(uint(bits) + index * sizeof(T), newValue); }
    }
}

[ForceInline] __generic<T> __prefix T operator*(GpuPtr<T> p)    { return p[0]; }
// A load through the UAV, which sees what this dispatch or draw wrote before it (the SRV's loads may not).
[ForceInline] __generic<T> T loadWritten(GpuPtr<T> p, uint index) { return getWriteBuffer(p.bits).Load<T>(uint(p.bits) + index * sizeof(T)); }
__generic<T> GpuPtr<T> operator+(GpuPtr<T> p, uint count)       { GpuPtr<T> result = { p.bits + count * sizeof(T) }; return result; }
__generic<T> GpuPtr<T> operator+(GpuPtr<T> p, int count)        { GpuPtr<T> result = { p.bits + uint64_t(int64_t(count) * sizeof(T)) }; return result; }
__generic<T> bool isNull(GpuPtr<T> p)                           { return p.bits == 0; }
__generic<T> bool notNull(GpuPtr<T> p)                          { return p.bits != 0; }

uint getWordOffset(GpuPtr<uint> p, uint index)
{
    return uint(p.bits) + index * 4;
}

void atomicAdd(GpuPtr<uint> p, uint index, uint value)                          { getWriteBuffer(p.bits).InterlockedAdd(getWordOffset(p, index), value); }
void atomicAdd(GpuPtr<uint> p, uint index, uint value, out uint original)       { getWriteBuffer(p.bits).InterlockedAdd(getWordOffset(p, index), value, original); }
void atomicMin(GpuPtr<uint> p, uint index, uint value)                          { getWriteBuffer(p.bits).InterlockedMin(getWordOffset(p, index), value); }
void atomicMin(GpuPtr<uint> p, uint index, uint value, out uint original)       { getWriteBuffer(p.bits).InterlockedMin(getWordOffset(p, index), value, original); }
void atomicMax(GpuPtr<uint> p, uint index, uint value)                          { getWriteBuffer(p.bits).InterlockedMax(getWordOffset(p, index), value); }
void atomicMax(GpuPtr<uint> p, uint index, uint value, out uint original)       { getWriteBuffer(p.bits).InterlockedMax(getWordOffset(p, index), value, original); }
void atomicCompareExchange(GpuPtr<uint> p, uint index, uint compare, uint value, out uint original)
{
    getWriteBuffer(p.bits).InterlockedCompareExchange(getWordOffset(p, index), compare, value, original);
}
void atomicMax(GpuPtr<uint64_t> p, uint index, uint64_t value)                  { getWriteBuffer(p.bits).InterlockedMax64(uint(p.bits) + index * 8, value); }

#define storeField(p, field, offset, value)                     getWriteBuffer((p).bits).Store(uint((p).bits) + (offset), value)
#define atomicAddField(p, field, offset, ...)                   getWriteBuffer((p).bits).InterlockedAdd(uint((p).bits) + (offset), __VA_ARGS__)
#define atomicMinField(p, field, offset, ...)                   getWriteBuffer((p).bits).InterlockedMin(uint((p).bits) + (offset), __VA_ARGS__)
#define atomicMaxField(p, field, offset, ...)                   getWriteBuffer((p).bits).InterlockedMax(uint((p).bits) + (offset), __VA_ARGS__)
#define atomicCompareExchangeField(p, field, offset, ...)       getWriteBuffer((p).bits).InterlockedCompareExchange(uint((p).bits) + (offset), __VA_ARGS__)
#define atomicAddElementField(p, index, field, offset, ...)     atomicAddField((p) + (index), field, offset, __VA_ARGS__)
#define loadArrayField(p, field, offset, index, Type)           getReadBuffer((p).bits).Load<Type>(uint((p).bits) + (offset) + (index) * sizeof(Type))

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

// A sampled texture's index holds its sampler's in the high 16 bits. A multisampled texture is read with Load, with no
// sampler, so callers keep it in a var: Sampler2DMS on SPIR-V, Texture2DMS here.
BindlessTexture getTexture(uint index)
{
    BindlessTexture result = { *DescriptorHandle<Texture2D<float4>>(uint2(index & 0xFFFF, 0)), *DescriptorHandle<SamplerState>(uint2(index >> 16, 0)) };
    return result;
}

// A texture whose index may differ between neighbouring threads (a decal's, a particle emitter's): both heap indices
// are marked non-uniform. NonUniformResourceIndex around the whole index does not reach them through the split above.
BindlessTexture getTextureNonUniform(uint index)
{
    BindlessTexture result = { *DescriptorHandle<Texture2D<float4>>(uint2(NonUniformResourceIndex(index & 0xFFFF), 0)),
                               *DescriptorHandle<SamplerState>(uint2(NonUniformResourceIndex(index >> 16), 0)) };
    return result;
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

#error "GpuPtr on WGSL reads the storage pools, which come with WebGPU's tier B bindings (development plan, phase 6, PR 10)."

#else

typealias GpuPtr<T> = T*;

[ForceInline] __generic<T> bool isNull(GpuPtr<T> p)   { return p == nullptr; }
[ForceInline] __generic<T> bool notNull(GpuPtr<T> p)  { return p != nullptr; }

// p[index]: a pointer's loads see every earlier write of the dispatch on SPIR-V.
#define loadWritten(p, index)                   ((p)[index])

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

Sampler2D getTexture(uint index)                    { return gTextures[index]; }
Sampler2D getTextureNonUniform(uint index)          { return gTextures[NonUniformResourceIndex(index)]; }
SamplerCube getCubeTexture(uint index)              { return gCubeTextures[index]; }
Sampler2DMS<float4> getMsTexture(uint index)        { return gMsTextures[index]; }
Sampler2DMS<float> getMsDepthTexture(uint index)    { return gMsDepthTextures[index]; }
RWTexture2DArray<float4> getStorageImage(uint index) { return gStorageImages[index]; }

#endif
// clang-format on
