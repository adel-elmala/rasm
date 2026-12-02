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
        get                 { return getReadBuffer(bits).Load<T>(uint(bits) + index * sizeof(T)); }
        [nonmutating] set   { getWriteBuffer(bits).Store<T>(uint(bits) + index * sizeof(T), newValue); }
    }
}

__generic<T> __prefix T operator*(GpuPtr<T> p)                  { return p[0]; }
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

// The ExecuteIndirect command's two root constants: the draw's index in its call and its first instance.
struct DrawConstants
{
    uint        drawIndex;
    uint        firstInstance;
};

ConstantBuffer<DrawConstants> gDrawConstants : register(b1);

uint getCallDrawIndex()                 { return gDrawConstants.drawIndex; }
uint getInstanceIndex(uint instanceId)  { return gDrawConstants.firstInstance + instanceId; }

// A sampled texture's index holds its sampler's in the high 16 bits. A multisampled texture is read with Load, with no
// sampler, so callers keep it in a var: Sampler2DMS on SPIR-V, Texture2DMS here.
Sampler2D getTexture(uint index)                    { return *DescriptorHandle<Sampler2D>(uint2(index & 0xFFFF, index >> 16)); }
SamplerCube getCubeTexture(uint index)              { return *DescriptorHandle<SamplerCube>(uint2(index & 0xFFFF, index >> 16)); }
Texture2DMS<float4> getMsTexture(uint index)        { return *DescriptorHandle<Texture2DMS<float4>>(uint2(index & 0xFFFF, 0)); }
Texture2DMS<float> getMsDepthTexture(uint index)    { return *DescriptorHandle<Texture2DMS<float>>(uint2(index & 0xFFFF, 0)); }
RWTexture2DArray<float4> getStorageImage(uint index) { return *DescriptorHandle<RWTexture2DArray<float4>>(uint2(index, 0)); }

#elif defined(RASM_WGSL)

#error "GpuPtr on WGSL reads the storage pools, which come with WebGPU's tier B bindings (development plan, phase 6, PR 10)."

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

Sampler2D getTexture(uint index)                    { return gTextures[index]; }
SamplerCube getCubeTexture(uint index)              { return gCubeTextures[index]; }
Sampler2DMS<float4> getMsTexture(uint index)        { return gMsTextures[index]; }
Sampler2DMS<float> getMsDepthTexture(uint index)    { return gMsDepthTextures[index]; }
RWTexture2DArray<float4> getStorageImage(uint index) { return gStorageImages[index]; }

#endif
// clang-format on
