// clang-format off
#pragma once

// What each target reads its own way: the 64-bit GPU reference GpuPtr<T>, the draw and instance index, and the bindless
// textures (docs/guides/portable-gpu-references.html, development plan phase 6). A CPU struct holds a reference as a
// uint64_t on every target; only the meaning of its bits changes:
//
//   SPIR-V   a buffer device address. GpuPtr<T> is T*, so the code is the same as with pointers.
//   DXIL     bits 63..32: the buffer's raw SRV in the descriptor heap, its raw UAV right after it; bits 31..0: a byte offset.
//   WGSL     bits 63..32: a storage pool's slot; bits 31..0: a byte offset in it (phase 6, PR 10).
//   MSL      the buffer's GPU address, read as words in C++'s scalar layout (MSL's own structs pad a 3-vector).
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

// Tier B's draw slots (DeviceFacts::indirectDrawCount false): WGSL and MSL have no draw count, so the scene culls into
// draw slots, a record each, which the CPU draws one by one (cull.slang's slotMain).
#if defined(RASM_WGSL) || defined(RASM_METAL)
#define RASM_DRAW_SLOTS
#endif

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
__generic<T> GpuPtr<uint> getWords(GpuPtr<T> p)                 { GpuPtr<uint> words = { p.bits }; return words; }
__generic<T> GpuPtr<uint2> getWordPairs(GpuPtr<T> p)            { GpuPtr<uint2> pairs = { p.bits }; return pairs; }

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
void atomicExchange(GpuPtr<uint> p, uint index, uint value, out uint original)  { getBuffer(p.bits).InterlockedExchange(getWordOffset(p, index), value, original); }
void atomicMax(GpuPtr<uint64_t> p, uint index, uint64_t value)                  { getBuffer(p.bits).InterlockedMax64(uint(p.bits) + index * 8, value); }
uint atomicLoad(GpuPtr<uint> p, uint index)                                     { return getBuffer(p.bits).Load(getWordOffset(p, index)); }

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
RWTexture2DArray<float4> getStorageSource(uint index) { return getStorageImage(index); }

#elif defined(RASM_METAL)

// Metal (development plan, phase 6, "Metal"; docs/guides/metal.html). The reference is the buffer's GPU address
// (MTLBuffer::gpuAddress) plus a byte offset, as on SPIR-V, but MSL aligns a 3-vector to 16 bytes and Slang has no scalar
// layout for MSL, so T* would read C++'s structs at the wrong offsets. The words at the address are read instead, as a
// byte address buffer, with Slang's Load<T> and Store<T>, which keep C++'s scalar layout, as on DXIL: the same forms
// (storeField, the atomic*Field macros, loadArrayField), with the address in place of DXIL's heap index and offset.

RWByteAddressBuffer getBuffer(uint64_t address)
{
    __target_switch
    {
    case metal: __intrinsic_asm "((uint device*)($0))";
    }
}

struct GpuPtr<T>
{
    uint64_t    bits;

    __subscript(uint index) -> T
    {
        [ForceInline] get   { return getBuffer(bits).Load<T>(index * sizeof(T)); }
        [nonmutating] set   { getBuffer(bits).Store<T>(index * sizeof(T), newValue); }
    }
}

[ForceInline] __generic<T> __prefix T operator*(GpuPtr<T> p)    { return p[0]; }
__generic<T> GpuPtr<T> operator+(GpuPtr<T> p, uint count)       { GpuPtr<T> result = { p.bits + count * sizeof(T) }; return result; }
__generic<T> GpuPtr<T> operator+(GpuPtr<T> p, int count)        { GpuPtr<T> result = { p.bits + uint64_t(int64_t(count) * sizeof(T)) }; return result; }
__generic<T> bool isNull(GpuPtr<T> p)                           { return p.bits == 0; }
__generic<T> bool notNull(GpuPtr<T> p)                          { return p.bits != 0; }
__generic<T> GpuPtr<uint> getWords(GpuPtr<T> p)                 { GpuPtr<uint> words = { p.bits }; return words; }
__generic<T> GpuPtr<uint2> getWordPairs(GpuPtr<T> p)            { GpuPtr<uint2> pairs = { p.bits }; return pairs; }

void atomicAdd(GpuPtr<uint> p, uint index, uint value)                          { getBuffer(p.bits).InterlockedAdd(index * 4, value); }
void atomicAdd(GpuPtr<uint> p, uint index, uint value, out uint original)       { getBuffer(p.bits).InterlockedAdd(index * 4, value, original); }
void atomicMin(GpuPtr<uint> p, uint index, uint value)                          { getBuffer(p.bits).InterlockedMin(index * 4, value); }
void atomicMin(GpuPtr<uint> p, uint index, uint value, out uint original)       { getBuffer(p.bits).InterlockedMin(index * 4, value, original); }
void atomicMax(GpuPtr<uint> p, uint index, uint value)                          { getBuffer(p.bits).InterlockedMax(index * 4, value); }
void atomicMax(GpuPtr<uint> p, uint index, uint value, out uint original)       { getBuffer(p.bits).InterlockedMax(index * 4, value, original); }
void atomicCompareExchange(GpuPtr<uint> p, uint index, uint compare, uint value, out uint original)
{
    getBuffer(p.bits).InterlockedCompareExchange(index * 4, compare, value, original);
}
void atomicExchange(GpuPtr<uint> p, uint index, uint value, out uint original)  { getBuffer(p.bits).InterlockedExchange(index * 4, value, original); }
uint atomicLoad(GpuPtr<uint> p, uint index)                                     { return getBuffer(p.bits).Load(index * 4); }

// Slang has no 64-bit atomics on Metal; MSL's atomic_ulong has max on GPUs that have them (Device::hasBufferInt64Atomics).
void atomicMax64(uint64_t address, uint64_t value)
{
    __target_switch
    {
    case metal: __intrinsic_asm "atomic_max_explicit((device atomic_ulong*)($0), $1, memory_order_relaxed)";
    }
}

void atomicMax(GpuPtr<uint64_t> p, uint index, uint64_t value)                  { atomicMax64(p.bits + index * 8, value); }

#define storeField(p, field, offset, value)                     getBuffer((p).bits).Store((offset), value)
#define atomicAddField(p, field, offset, ...)                   getBuffer((p).bits).InterlockedAdd((offset), __VA_ARGS__)
#define atomicMinField(p, field, offset, ...)                   getBuffer((p).bits).InterlockedMin((offset), __VA_ARGS__)
#define atomicMaxField(p, field, offset, ...)                   getBuffer((p).bits).InterlockedMax((offset), __VA_ARGS__)
#define atomicCompareExchangeField(p, field, offset, ...)       getBuffer((p).bits).InterlockedCompareExchange((offset), __VA_ARGS__)
#define atomicAddElementField(p, index, field, offset, ...)     atomicAddField((p) + (index), field, offset, __VA_ARGS__)
#define loadArrayField(p, field, offset, index, Type)           getBuffer((p).bits).Load<Type>((offset) + (index) * sizeof(Type))
#define loadElementArrayField(p, element, field, offset, index, Type)   loadArrayField((p) + (element), field, offset, index, Type)

#define DXIL_UNROLL

// Push constants are an MSL struct in the constant address space: a uint2 after a 64-bit reference is where C++'s two
// words are.
typealias PushConstantPadding2 = uint2;

// A draw's index in its call, from a small buffer the device binds at buffer(1) (phase 6, PR 15: the scene's indirect
// draws). Metal's [[instance_id]] counts from the draw's first instance already, as WGSL's instance_index does.
struct DrawConstants
{
    uint        drawIndex;
    uint        firstInstance;
};

ConstantBuffer<DrawConstants> gDrawConstants : register(b1);

uint getCallDrawIndex()                 { return gDrawConstants.drawIndex; }
uint getInstanceIndex(uint instanceId)  { return instanceId; }

// The bindless textures (argument buffers, tier 2): tables of MTLResourceIDs in GPU memory, whose addresses the device
// binds at buffer(2). A sampled texture's index holds its texture's slot in the low 16 bits and its sampler's in the high
// ones (Sampler::textureIndexBits), as on DXIL; the storage images come after the textures' slots.
struct BindlessTables
{
    uint64_t    textures;   // MTLResourceID per slot: MAX_BINDLESS_TEXTURES textures, then the storage images
    uint64_t    samplers;   // MTLResourceID per sampler slot
};

ConstantBuffer<BindlessTables> gBindless : register(b2);

static const uint STORAGE_IMAGE_HEAP_BASE = 65536;

Texture2D<float4> getTableTexture(uint slot)            { return *((DescriptorHandle<Texture2D<float4>>*)gBindless.textures)[slot]; }
TextureCube<float4> getTableCubeTexture(uint slot)      { return *((DescriptorHandle<TextureCube<float4>>*)gBindless.textures)[slot]; }
SamplerState getTableSampler(uint slot)                 { return *((DescriptorHandle<SamplerState>*)gBindless.samplers)[slot]; }

// A texture and a sampler of its own, with the methods the shaders call, as on DXIL.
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

// Metal indexes an argument buffer by any index in a thread, so a texture that differs between neighbouring threads needs
// no mark.
BindlessTexture getTexture(uint index)
{
    BindlessTexture result = { getTableTexture(index & 0xFFFF), getTableSampler(index >> 16) };
    return result;
}

BindlessTexture getTextureNonUniform(uint index)    { return getTexture(index); }

BindlessCubeTexture getCubeTexture(uint index)
{
    BindlessCubeTexture result = { getTableCubeTexture(index & 0xFFFF), getTableSampler(index >> 16) };
    return result;
}

// Slang 2026.7 gives MSL's texture2d_ms an int2 location and get_width a mip level: both stop Apple's compiler. These
// write the two calls themselves.
float4 readMs(Texture2DMS<float4> texture, int2 location, int sample)
{
    __target_switch { case metal: __intrinsic_asm "$0.read(uint2($1), uint($2))"; }
}
float readMsDepth(Texture2DMS<float> texture, int2 location, int sample)
{
    __target_switch { case metal: __intrinsic_asm "$0.read(uint2($1), uint($2)).x"; }
}
uint getMsWidth(Texture2DMS<float4> texture)    { __target_switch { case metal: __intrinsic_asm "$0.get_width()"; } }
uint getMsHeight(Texture2DMS<float4> texture)   { __target_switch { case metal: __intrinsic_asm "$0.get_height()"; } }
uint getMsSamples(Texture2DMS<float4> texture)  { __target_switch { case metal: __intrinsic_asm "$0.get_num_samples()"; } }

struct BindlessMsTexture
{
    Texture2DMS<float4> texture;

    float4 Load(int2 location, int sample)                                  { return readMs(texture, location, sample); }
    void GetDimensions(out uint width, out uint height, out uint samples)   { width = getMsWidth(texture); height = getMsHeight(texture); samples = getMsSamples(texture); }
};

struct BindlessMsDepthTexture
{
    Texture2DMS<float> texture;

    float Load(int2 location, int sample)   { return readMsDepth(texture, location, sample); }
};

BindlessMsTexture getMsTexture(uint index)
{
    BindlessMsTexture result = { *((DescriptorHandle<Texture2DMS<float4>>*)gBindless.textures)[index & 0xFFFF] };
    return result;
}

BindlessMsDepthTexture getMsDepthTexture(uint index)
{
    BindlessMsDepthTexture result = { *((DescriptorHandle<Texture2DMS<float>>*)gBindless.textures)[index & 0xFFFF] };
    return result;
}

RWTexture2DArray<float4> getStorageImage(uint index) { return *((DescriptorHandle<RWTexture2DArray<float4>>*)gBindless.textures)[STORAGE_IMAGE_HEAP_BASE + index]; }
RWTexture2DArray<float4> getStorageSource(uint index) { return getStorageImage(index); }

#elif defined(RASM_WGSL)

// Tier B (development plan, phase 6, "WebGPU (tier B)"; docs/guides/webgpu.html). WGSL has no 64-bit integers: the
// reference is two words, the C++ uint64_t's low one a byte offset (x), its high one a storage pool's slot (y). The pools
// are POOL_COUNT buffers in group 0 after the push constants, read as words (array<u32>) with Slang's Load<T>, which keeps
// C++'s scalar layout where WGSL's own structs align a vec3 to 16 bytes. 0 is null: pool 0 never hands out its first
// bytes. A render pipeline sees the pools read-only (a vertex shader may not have a read-write buffer): the shader
// compiler declares them so for the vertex and fragment stages, and a store from those stages stops Tint.
//
// WGSL has no Interlocked* functions on such words, and WebGPU refuses a second, atomic view of a written binding, so a
// buffer atomics write (BufferDesc::gpuAtomics) lives in the atomic pool, bound only as atomic<u32>: its references have
// ATOMIC_POOL_SLOT in y, and the atomic functions reach its words by x. Its words are reached only through them.

static const uint POOL_COUNT = 6;
static const uint ATOMIC_POOL_SLOT = 6;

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
__generic<T> GpuPtr<uint> getWords(GpuPtr<T> p)                 { GpuPtr<uint> words = { p.bits }; return words; }
__generic<T> GpuPtr<uint2> getWordPairs(GpuPtr<T> p)            { GpuPtr<uint2> pairs = { p.bits }; return pairs; }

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
void atomicExchange(GpuPtr<uint> p, uint index, uint value, out uint original)  { original = gAtomicPool[getAtomicWord(p, index)].exchange(value); }
uint atomicLoad(GpuPtr<uint> p, uint index)                                     { return gAtomicPool[getAtomicWord(p, index)].load(); }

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

// Group counters: WGSL's workgroup atomics are atomic<u32>, read and written through their own functions.
typealias GroupAtomic = Atomic<uint>;

#define groupAtomicLoad(x)                                      (x).load()
#define groupAtomicStore(x, value)                              (x).store(value)
#define groupAtomicAdd(x, value)                                (x).add(value)
#define groupAtomicAddOut(x, value, original)                   ((original) = (x).add(value))
#define groupAtomicMin(x, value)                                (x).min(value)
#define groupAtomicMax(x, value)                                (x).max(value)
#define groupAtomicOr(x, value)                                 (x).or(value)

// A value every thread of a group reads alike from a buffer, as a uniform one: WGSL takes what a read-write buffer holds
// as non-uniform, and allows a barrier only in uniform control flow. Each thread stores it in the group variable shared,
// which workgroupUniformLoad reads back after a barrier; shared is not stored again before another barrier.
#define GROUP_UNIFORM(Type, name, shared, value)                shared = (value); Type name = workgroupUniformLoad(shared)

// A draw's index in its call, from a uniform: 0 for every draw (WebGPUBindings's group 3). Tier B's shaders find a draw by
// its instance index (getSceneDrawIndex, getIndirectInstanceIndex), so a call's draws can be one MultiDrawIndirect. WGSL's
// instance_index counts from the draw's first instance already.
struct DrawConstants
{
    uint        drawIndex;
    uint        firstInstance;
};

[[vk::binding(0, 3)]] ConstantBuffer<DrawConstants> gDrawConstants;

uint getCallDrawIndex()                 { return gDrawConstants.drawIndex; }
uint getInstanceIndex(uint instanceId)  { return instanceId; }

// Core WGSL has no arrays of textures and keeps no texture or sampler in a variable. A pass's textures are a bind group of
// slots (group 1, WebGPUBindings's pass groups): PASS_TEXTURES 2D textures that filter, slot k with sampler
// k % PASS_SAMPLERS, PASS_RAW_TEXTURES 2D textures that do not (depth, 32-bit float without float32-filterable), read
// with one nearest sampler, PASS_CUBE_TEXTURES cubes with theirs, PASS_RAW_CUBE_TEXTURES cubes that do not filter (a
// point light's shadow) with the nearest sampler, PASS_MS_TEXTURES multisampled colors, one multisampled depth (the
// pass's own, read with no index), PASS_STORAGE_IMAGES storage images, which a shader only writes (core WebGPU reads no
// rgba16float storage image, D76), and one more that it reads (getStorageSource). A draw's material textures are a group of their own (group 2, MATERIAL_TEXTURES slots, bound per draw slot of
// the scene, and a raw slot for one that does not filter, a terrain's heights, read with the pass's nearest sampler). gPassSlots and gMaterialSlots hold the bindless index of each slot's texture (a storage image's slot in the
// set's storage images): getTexture finds the slot whose index the shader asks for, the material's numbered from
// MATERIAL_SLOT, and each sample picks its slot in a switch around the sample call. A texture neither group holds samples
// as 0.
static const uint PASS_TEXTURES         = 12;
static const uint PASS_RAW_TEXTURES     = 8;
static const uint PASS_CUBE_TEXTURES    = 3;
static const uint PASS_RAW_CUBE_TEXTURES = 4;
static const uint PASS_MS_TEXTURES      = 3;
static const uint PASS_STORAGE_IMAGES   = 2;
static const uint PASS_CUBE_SLOT        = PASS_TEXTURES + PASS_RAW_TEXTURES;            // the cubes' first index in gPassSlots
static const uint PASS_RAW_CUBE_SLOT    = PASS_CUBE_SLOT + PASS_CUBE_TEXTURES;          // the raw cubes'
static const uint PASS_MS_SLOT          = PASS_RAW_CUBE_SLOT + PASS_RAW_CUBE_TEXTURES;  // the multisampled colors'
static const uint PASS_STORAGE_SLOT     = PASS_MS_SLOT + PASS_MS_TEXTURES;              // the storage images'
static const uint MATERIAL_TEXTURES     = 6;
static const uint MATERIAL_SLOT         = 32;           // getTexture's slot of the material's first texture
static const uint NO_TEXTURE_SLOT       = 0xFFFFFFFF;

struct PassTextureSlots
{
    uint4       indices[8];     // 0-11 the 2D textures, 12-19 the raw ones, 20-22 the cubes, 23-26 the raw cubes, 27-29 the multisampled colors, 30-31 the storage images
};

struct MaterialTextureSlots
{
    uint4       indices[2];     // 0-5 the material's textures (PbrSlot order), 6 its raw one
};

[[vk::binding(0, 1)]]  Texture2D<float4>    gPassTexture0;
[[vk::binding(1, 1)]]  Texture2D<float4>    gPassTexture1;
[[vk::binding(2, 1)]]  Texture2D<float4>    gPassTexture2;
[[vk::binding(3, 1)]]  Texture2D<float4>    gPassTexture3;
[[vk::binding(4, 1)]]  Texture2D<float4>    gPassTexture4;
[[vk::binding(5, 1)]]  Texture2D<float4>    gPassTexture5;
[[vk::binding(6, 1)]]  Texture2D<float4>    gPassTexture6;
[[vk::binding(7, 1)]]  Texture2D<float4>    gPassTexture7;
[[vk::binding(8, 1)]]  Texture2D<float4>    gPassTexture8;
[[vk::binding(9, 1)]]  Texture2D<float4>    gPassTexture9;
[[vk::binding(10, 1)]] Texture2D<float4>    gPassTexture10;
[[vk::binding(11, 1)]] Texture2D<float4>    gPassTexture11;
[[vk::binding(12, 1)]] Texture2D<float4>    gPassRawTexture0;
[[vk::binding(13, 1)]] Texture2D<float4>    gPassRawTexture1;
[[vk::binding(14, 1)]] Texture2D<float4>    gPassRawTexture2;
[[vk::binding(15, 1)]] Texture2D<float4>    gPassRawTexture3;
[[vk::binding(16, 1)]] Texture2D<float4>    gPassRawTexture4;
[[vk::binding(17, 1)]] Texture2D<float4>    gPassRawTexture5;
[[vk::binding(18, 1)]] Texture2D<float4>    gPassRawTexture6;
[[vk::binding(19, 1)]] Texture2D<float4>    gPassRawTexture7;
[[vk::binding(20, 1)]] SamplerState         gPassSampler0;
[[vk::binding(21, 1)]] SamplerState         gPassSampler1;
[[vk::binding(22, 1)]] SamplerState         gPassSampler2;
[[vk::binding(23, 1)]] SamplerState         gPassSampler3;
[[vk::binding(24, 1)]] SamplerState         gPassSampler4;
[[vk::binding(25, 1)]] SamplerState         gPassSampler5;
[[vk::binding(26, 1)]] SamplerState         gPassRawSampler;
[[vk::binding(27, 1)]] TextureCube<float4>  gPassCubeTexture0;
[[vk::binding(28, 1)]] TextureCube<float4>  gPassCubeTexture1;
[[vk::binding(29, 1)]] TextureCube<float4>  gPassCubeTexture2;
[[vk::binding(30, 1)]] SamplerState         gPassCubeSampler0;
[[vk::binding(31, 1)]] SamplerState         gPassCubeSampler1;
[[vk::binding(32, 1)]] SamplerState         gPassCubeSampler2;
[[vk::binding(33, 1)]] TextureCube<float4>  gPassRawCubeTexture0;
[[vk::binding(34, 1)]] TextureCube<float4>  gPassRawCubeTexture1;
[[vk::binding(35, 1)]] TextureCube<float4>  gPassRawCubeTexture2;
[[vk::binding(36, 1)]] TextureCube<float4>  gPassRawCubeTexture3;
[[vk::binding(37, 1)]] Texture2DMS<float4>  gPassMsTexture0;
[[vk::binding(38, 1)]] Texture2DMS<float4>  gPassMsTexture1;
[[vk::binding(39, 1)]] Texture2DMS<float4>  gPassMsTexture2;
[[vk::binding(40, 1)]] Texture2DMS<float>   gPassMsDepthTexture;
[[vk::binding(41, 1)]] [format("rgba16f")] WTexture2DArray<float4> gPassStorageImage0;
[[vk::binding(42, 1)]] [format("rgba16f")] WTexture2DArray<float4> gPassStorageImage1;
[[vk::binding(43, 1)]] ConstantBuffer<PassTextureSlots> gPassSlots;
[[vk::binding(44, 1)]] Texture2DArray<float4> gPassStorageSource;

[[vk::binding(0, 2)]]  Texture2D<float4>    gMaterialTexture0;
[[vk::binding(1, 2)]]  Texture2D<float4>    gMaterialTexture1;
[[vk::binding(2, 2)]]  Texture2D<float4>    gMaterialTexture2;
[[vk::binding(3, 2)]]  Texture2D<float4>    gMaterialTexture3;
[[vk::binding(4, 2)]]  Texture2D<float4>    gMaterialTexture4;
[[vk::binding(5, 2)]]  Texture2D<float4>    gMaterialTexture5;
[[vk::binding(6, 2)]]  SamplerState         gMaterialSampler0;
[[vk::binding(7, 2)]]  SamplerState         gMaterialSampler1;
[[vk::binding(8, 2)]]  SamplerState         gMaterialSampler2;
[[vk::binding(9, 2)]]  SamplerState         gMaterialSampler3;
[[vk::binding(10, 2)]] SamplerState         gMaterialSampler4;
[[vk::binding(11, 2)]] SamplerState         gMaterialSampler5;
[[vk::binding(12, 2)]] ConstantBuffer<MaterialTextureSlots> gMaterialSlots;
[[vk::binding(13, 2)]] Texture2D<float4>    gMaterialRawTexture;

// The slot of index among four slots from base, else slot; the last that matches. Every word is read at a constant
// offset: a loop that read gPassSlots's words at a variable index cost each texture lookup so much that a full-screen
// pass took 0.2 to 0.3 ms more on Dawn's Vulkan backend, whatever its work (P45, P47).
uint matchSlots(uint4 indices, uint index, uint base, uint slot)
{
    slot = indices.x == index ? base : slot;
    slot = indices.y == index ? base + 1 : slot;
    slot = indices.z == index ? base + 2 : slot;
    slot = indices.w == index ? base + 3 : slot;
    return slot;
}

// A 2D texture's slot: the pass's 2D and raw ones (0-19), else the material's (MATERIAL_SLOT + 0-6).
uint find2DTextureSlot(uint index)
{
    uint slot = NO_TEXTURE_SLOT;
    slot = matchSlots(gPassSlots.indices[0], index, 0, slot);
    slot = matchSlots(gPassSlots.indices[1], index, 4, slot);
    slot = matchSlots(gPassSlots.indices[2], index, 8, slot);
    slot = matchSlots(gPassSlots.indices[3], index, 12, slot);
    slot = matchSlots(gPassSlots.indices[4], index, 16, slot);
    slot = matchSlots(gMaterialSlots.indices[0], index, MATERIAL_SLOT, slot);
    const uint4 material = gMaterialSlots.indices[1];  // its w is padding
    slot = material.x == index ? MATERIAL_SLOT + 4 : slot;
    slot = material.y == index ? MATERIAL_SLOT + 5 : slot;
    return material.z == index ? MATERIAL_SLOT + 6 : slot;
}

// A cube's slot (20-26: 3 cubes, 4 raw cubes).
uint findCubeTextureSlot(uint index)
{
    const uint4 last = gPassSlots.indices[6];           // its w is slot 27, the first multisampled one
    uint slot = matchSlots(gPassSlots.indices[5], index, PASS_CUBE_SLOT, NO_TEXTURE_SLOT);
    slot = last.x == index ? PASS_CUBE_SLOT + 4 : slot;
    slot = last.y == index ? PASS_CUBE_SLOT + 5 : slot;
    return last.z == index ? PASS_CUBE_SLOT + 6 : slot;
}

// A multisampled color's slot (27-29).
uint findMsTextureSlot(uint index)
{
    const uint4 last = gPassSlots.indices[7];
    uint slot = gPassSlots.indices[6].w == index ? PASS_MS_SLOT : NO_TEXTURE_SLOT;
    slot = last.x == index ? PASS_MS_SLOT + 1 : slot;
    return last.y == index ? PASS_MS_SLOT + 2 : slot;
}

// A storage image's slot (30-31), by a loop: read at constant offsets (gPassSlots.indices[7].z and .w), as the other
// lookups are, the storage passes (TAA, bloom) wrote nothing on Dawn's D3D12 backend, and frames that end in one were
// black (B56). Only compute passes look one up, once a thread.
uint findStorageSlot(uint index)
{
    uint slot = NO_TEXTURE_SLOT;
    [unroll]
    for (uint i = PASS_STORAGE_SLOT; i < PASS_STORAGE_SLOT + PASS_STORAGE_IMAGES; ++i)
    {
        if (gPassSlots.indices[i / 4][i % 4] == index)
            slot = i;
    }
    return slot;
}

// The sample call c(texture, sampler) on the slot's texture; 0 for no slot. The cases break instead of returning: the
// Tint in Chrome puts a test of a volatile variable around every return in a switch, which the Metal compiler cannot
// remove. With 28 of them at each sample call, the scene's pixels took 11 times as long in Chrome on an M4 Pro (P55).
#define PASS_TEXTURE_SWITCH(slot, c)                                                                                    \
    float4 picked = float4(0.0);                                                                                        \
    switch (slot)                                                                                                       \
    {                                                                                                                   \
    case 0:     picked = c(gPassTexture0, gPassSampler0); break;                                                        \
    case 1:     picked = c(gPassTexture1, gPassSampler1); break;                                                        \
    case 2:     picked = c(gPassTexture2, gPassSampler2); break;                                                        \
    case 3:     picked = c(gPassTexture3, gPassSampler3); break;                                                        \
    case 4:     picked = c(gPassTexture4, gPassSampler4); break;                                                        \
    case 5:     picked = c(gPassTexture5, gPassSampler5); break;                                                        \
    case 6:     picked = c(gPassTexture6, gPassSampler0); break;                                                        \
    case 7:     picked = c(gPassTexture7, gPassSampler1); break;                                                        \
    case 8:     picked = c(gPassTexture8, gPassSampler2); break;                                                        \
    case 9:     picked = c(gPassTexture9, gPassSampler3); break;                                                        \
    case 10:    picked = c(gPassTexture10, gPassSampler4); break;                                                       \
    case 11:    picked = c(gPassTexture11, gPassSampler5); break;                                                       \
    case 12:    picked = c(gPassRawTexture0, gPassRawSampler); break;                                                   \
    case 13:    picked = c(gPassRawTexture1, gPassRawSampler); break;                                                   \
    case 14:    picked = c(gPassRawTexture2, gPassRawSampler); break;                                                   \
    case 15:    picked = c(gPassRawTexture3, gPassRawSampler); break;                                                   \
    case 16:    picked = c(gPassRawTexture4, gPassRawSampler); break;                                                   \
    case 17:    picked = c(gPassRawTexture5, gPassRawSampler); break;                                                   \
    case 18:    picked = c(gPassRawTexture6, gPassRawSampler); break;                                                   \
    case 19:    picked = c(gPassRawTexture7, gPassRawSampler); break;                                                   \
    case 32:    picked = c(gMaterialTexture0, gMaterialSampler0); break;                                                \
    case 33:    picked = c(gMaterialTexture1, gMaterialSampler1); break;                                                \
    case 34:    picked = c(gMaterialTexture2, gMaterialSampler2); break;                                                \
    case 35:    picked = c(gMaterialTexture3, gMaterialSampler3); break;                                                \
    case 36:    picked = c(gMaterialTexture4, gMaterialSampler4); break;                                                \
    case 37:    picked = c(gMaterialTexture5, gMaterialSampler5); break;                                                \
    case 38:    picked = c(gMaterialRawTexture, gPassRawSampler); break;                                                \
    default:    break;                                                                                                  \
    }                                                                                                                   \
    return picked;

#define PASS_CUBE_SWITCH(slot, c)                                                                                       \
    float4 picked = float4(0.0);                                                                                        \
    switch (slot)                                                                                                       \
    {                                                                                                                   \
    case 20:    picked = c(gPassCubeTexture0, gPassCubeSampler0); break;                                                \
    case 21:    picked = c(gPassCubeTexture1, gPassCubeSampler1); break;                                                \
    case 22:    picked = c(gPassCubeTexture2, gPassCubeSampler2); break;                                                \
    case 23:    picked = c(gPassRawCubeTexture0, gPassRawSampler); break;                                               \
    case 24:    picked = c(gPassRawCubeTexture1, gPassRawSampler); break;                                               \
    case 25:    picked = c(gPassRawCubeTexture2, gPassRawSampler); break;                                               \
    case 26:    picked = c(gPassRawCubeTexture3, gPassRawSampler); break;                                               \
    default:    break;                                                                                                  \
    }                                                                                                                   \
    return picked;

struct BindlessTexture
{
    uint        slot;

    float4 Sample(float2 uv)
    {
#define SAMPLE_CALL(t, s) t.Sample(s, uv)
        PASS_TEXTURE_SWITCH(slot, SAMPLE_CALL)
#undef SAMPLE_CALL
    }
    float4 SampleBias(float2 uv, float bias)
    {
#define SAMPLE_CALL(t, s) t.SampleBias(s, uv, bias)
        PASS_TEXTURE_SWITCH(slot, SAMPLE_CALL)
#undef SAMPLE_CALL
    }
    float4 SampleGrad(float2 uv, float2 dx, float2 dy)
    {
#define SAMPLE_CALL(t, s) t.SampleGrad(s, uv, dx, dy)
        PASS_TEXTURE_SWITCH(slot, SAMPLE_CALL)
#undef SAMPLE_CALL
    }
    float4 SampleLevel(float2 uv, float lod)
    {
#define SAMPLE_CALL(t, s) t.SampleLevel(s, uv, lod)
        PASS_TEXTURE_SWITCH(slot, SAMPLE_CALL)
#undef SAMPLE_CALL
    }
    float4 Gather(float2 uv)
    {
#define SAMPLE_CALL(t, s) t.Gather(s, uv)
        PASS_TEXTURE_SWITCH(slot, SAMPLE_CALL)
#undef SAMPLE_CALL
    }
    float4 Load(int3 location)
    {
#define SAMPLE_CALL(t, s) t.Load(location)
        PASS_TEXTURE_SWITCH(slot, SAMPLE_CALL)
#undef SAMPLE_CALL
    }
    void GetDimensions(out uint width, out uint height)
    {
        width = 0;
        height = 0;
        switch (slot)
        {
        case 0:     gPassTexture0.GetDimensions(width, height); break;
        case 1:     gPassTexture1.GetDimensions(width, height); break;
        case 2:     gPassTexture2.GetDimensions(width, height); break;
        case 3:     gPassTexture3.GetDimensions(width, height); break;
        case 4:     gPassTexture4.GetDimensions(width, height); break;
        case 5:     gPassTexture5.GetDimensions(width, height); break;
        case 6:     gPassTexture6.GetDimensions(width, height); break;
        case 7:     gPassTexture7.GetDimensions(width, height); break;
        case 8:     gPassTexture8.GetDimensions(width, height); break;
        case 9:     gPassTexture9.GetDimensions(width, height); break;
        case 10:    gPassTexture10.GetDimensions(width, height); break;
        case 11:    gPassTexture11.GetDimensions(width, height); break;
        case 12:    gPassRawTexture0.GetDimensions(width, height); break;
        case 13:    gPassRawTexture1.GetDimensions(width, height); break;
        case 14:    gPassRawTexture2.GetDimensions(width, height); break;
        case 15:    gPassRawTexture3.GetDimensions(width, height); break;
        case 16:    gPassRawTexture4.GetDimensions(width, height); break;
        case 17:    gPassRawTexture5.GetDimensions(width, height); break;
        case 18:    gPassRawTexture6.GetDimensions(width, height); break;
        case 19:    gPassRawTexture7.GetDimensions(width, height); break;
        case 32:    gMaterialTexture0.GetDimensions(width, height); break;
        case 33:    gMaterialTexture1.GetDimensions(width, height); break;
        case 34:    gMaterialTexture2.GetDimensions(width, height); break;
        case 35:    gMaterialTexture3.GetDimensions(width, height); break;
        case 36:    gMaterialTexture4.GetDimensions(width, height); break;
        case 37:    gMaterialTexture5.GetDimensions(width, height); break;
        case 38:    gMaterialRawTexture.GetDimensions(width, height); break;
        }
    }
};

// A 2D texture of the pass that does not filter (a shadow map), which only the raw slots hold.
#define PASS_RAW_SWITCH(slot, c)                                                                                        \
    float4 picked = float4(0.0);                                                                                        \
    switch (slot)                                                                                                       \
    {                                                                                                                   \
    case 12:    picked = c(gPassRawTexture0, gPassRawSampler); break;                                                   \
    case 13:    picked = c(gPassRawTexture1, gPassRawSampler); break;                                                   \
    case 14:    picked = c(gPassRawTexture2, gPassRawSampler); break;                                                   \
    case 15:    picked = c(gPassRawTexture3, gPassRawSampler); break;                                                   \
    case 16:    picked = c(gPassRawTexture4, gPassRawSampler); break;                                                   \
    case 17:    picked = c(gPassRawTexture5, gPassRawSampler); break;                                                   \
    case 18:    picked = c(gPassRawTexture6, gPassRawSampler); break;                                                   \
    case 19:    picked = c(gPassRawTexture7, gPassRawSampler); break;                                                   \
    default:    break;                                                                                                  \
    }                                                                                                                   \
    return picked;

struct BindlessRawTexture
{
    uint        slot;

    float4 Gather(float2 uv)
    {
#define SAMPLE_CALL(t, s) t.Gather(s, uv)
        PASS_RAW_SWITCH(slot, SAMPLE_CALL)
#undef SAMPLE_CALL
    }
    void GetDimensions(out uint width, out uint height)
    {
        width = 0;
        height = 0;
        switch (slot)
        {
        case 12:    gPassRawTexture0.GetDimensions(width, height); break;
        case 13:    gPassRawTexture1.GetDimensions(width, height); break;
        case 14:    gPassRawTexture2.GetDimensions(width, height); break;
        case 15:    gPassRawTexture3.GetDimensions(width, height); break;
        case 16:    gPassRawTexture4.GetDimensions(width, height); break;
        case 17:    gPassRawTexture5.GetDimensions(width, height); break;
        case 18:    gPassRawTexture6.GetDimensions(width, height); break;
        case 19:    gPassRawTexture7.GetDimensions(width, height); break;
        }
    }
};

struct BindlessCubeTexture
{
    uint        slot;

    float4 SampleLevel(float3 direction, float lod)
    {
#define SAMPLE_CALL(t, s) t.SampleLevel(s, direction, lod)
        PASS_CUBE_SWITCH(slot, SAMPLE_CALL)
#undef SAMPLE_CALL
    }
    float4 Gather(float3 direction)
    {
#define SAMPLE_CALL(t, s) t.Gather(s, direction)
        PASS_CUBE_SWITCH(slot, SAMPLE_CALL)
#undef SAMPLE_CALL
    }
    void GetDimensions(out uint width, out uint height)
    {
        width = 0;
        height = 0;
        switch (slot)
        {
        case 20:    gPassCubeTexture0.GetDimensions(width, height); break;
        case 21:    gPassCubeTexture1.GetDimensions(width, height); break;
        case 22:    gPassCubeTexture2.GetDimensions(width, height); break;
        case 23:    gPassRawCubeTexture0.GetDimensions(width, height); break;
        case 24:    gPassRawCubeTexture1.GetDimensions(width, height); break;
        case 25:    gPassRawCubeTexture2.GetDimensions(width, height); break;
        case 26:    gPassRawCubeTexture3.GetDimensions(width, height); break;
        }
    }
    void GetDimensions(uint mip, out uint width, out uint height, out uint levels)
    {
        width = 0;
        height = 0;
        levels = 0;
        switch (slot)
        {
        case 20:    gPassCubeTexture0.GetDimensions(mip, width, height, levels); break;
        case 21:    gPassCubeTexture1.GetDimensions(mip, width, height, levels); break;
        case 22:    gPassCubeTexture2.GetDimensions(mip, width, height, levels); break;
        case 23:    gPassRawCubeTexture0.GetDimensions(mip, width, height, levels); break;
        case 24:    gPassRawCubeTexture1.GetDimensions(mip, width, height, levels); break;
        case 25:    gPassRawCubeTexture2.GetDimensions(mip, width, height, levels); break;
        case 26:    gPassRawCubeTexture3.GetDimensions(mip, width, height, levels); break;
        }
    }
};

// A multisampled color of the pass, read through its slot.
struct BindlessMsTexture
{
    uint        slot;

    float4 Load(int2 location, int sample)
    {
        float4 picked = float4(0.0);
        switch (slot)
        {
        case 27:    picked = gPassMsTexture0.Load(location, sample); break;
        case 28:    picked = gPassMsTexture1.Load(location, sample); break;
        case 29:    picked = gPassMsTexture2.Load(location, sample); break;
        default:    break;
        }
        return picked;
    }
    void GetDimensions(out uint width, out uint height, out uint samples)
    {
        width = 0;
        height = 0;
        samples = 0;
        switch (slot)
        {
        case 27:    gPassMsTexture0.GetDimensions(width, height, samples); break;
        case 28:    gPassMsTexture1.GetDimensions(width, height, samples); break;
        case 29:    gPassMsTexture2.GetDimensions(width, height, samples); break;
        }
    }
};

// A storage image of the pass, written through its slot.
struct BindlessStorageImage
{
    uint        slot;

    __subscript(uint3 location) -> float4
    {
        [nonmutating] set
        {
            if (slot == PASS_STORAGE_SLOT)
                gPassStorageImage0.Store(location, newValue);
            else if (slot == PASS_STORAGE_SLOT + 1)
                gPassStorageImage1.Store(location, newValue);
        }
    }

    void GetDimensions(out uint width, out uint height, out uint layers)
    {
        width = 0;
        height = 0;
        layers = 0;
        if (slot == PASS_STORAGE_SLOT)
            gPassStorageImage0.GetDimensions(width, height, layers);
        else if (slot == PASS_STORAGE_SLOT + 1)
            gPassStorageImage1.GetDimensions(width, height, layers);
    }
};

BindlessTexture getTexture(uint index)              { BindlessTexture result = { find2DTextureSlot(index) }; return result; }
BindlessTexture getTextureNonUniform(uint index)    { return getTexture(index); }
BindlessRawTexture getRawTexture(uint index)
{
    uint slot = matchSlots(gPassSlots.indices[3], index, 12, NO_TEXTURE_SLOT);
    BindlessRawTexture result = { matchSlots(gPassSlots.indices[4], index, 16, slot) };
    return result;
}
// The texture index of a material's slot (rasm::PbrSlot), read where the draw's material group holds it, with no search:
// it is one of two slots, the material's own or the raw one of a texture that does not filter. See-through draws and
// glyphs search, because a draw of theirs may have no material group.
BindlessTexture getMaterialTexture(uint index, uint slot)
{
#if defined(RASM_ALPHA_BLEND) || defined(RASM_GLYPHS)
    return getTexture(index);
#else
    BindlessTexture result = { gMaterialSlots.indices[1].z == index ? MATERIAL_SLOT + MATERIAL_TEXTURES : MATERIAL_SLOT + slot };
    return result;
#endif
}
BindlessCubeTexture getCubeTexture(uint index)      { BindlessCubeTexture result = { findCubeTextureSlot(index) }; return result; }
BindlessMsTexture getMsTexture(uint index)          { BindlessMsTexture result = { findMsTextureSlot(index) }; return result; }
Texture2DMS<float> getMsDepthTexture(uint index)    { return gPassMsDepthTexture; }
BindlessStorageImage getStorageImage(uint index)    { BindlessStorageImage result = { findStorageSlot(index) }; return result; }
Texture2DArray<float4> getStorageSource(uint index) { return gPassStorageSource; }

#else

typealias GpuPtr<T> = T*;

[ForceInline] __generic<T> bool isNull(GpuPtr<T> p)   { return p == nullptr; }
[ForceInline] __generic<T> bool notNull(GpuPtr<T> p)  { return p != nullptr; }
[ForceInline] __generic<T> GpuPtr<uint> getWords(GpuPtr<T> p)       { return (GpuPtr<uint>)p; }
[ForceInline] __generic<T> GpuPtr<uint2> getWordPairs(GpuPtr<T> p)  { return (GpuPtr<uint2>)p; }

// HLSL's Interlocked functions on p[index], with their other arguments after index: the value (compare and value for
// atomicCompareExchange), then the out variable for the original value, if any.
#define atomicAdd(p, index, ...)                InterlockedAdd((p)[index], __VA_ARGS__)
#define atomicMin(p, index, ...)                InterlockedMin((p)[index], __VA_ARGS__)
#define atomicMax(p, index, ...)                InterlockedMax((p)[index], __VA_ARGS__)
#define atomicCompareExchange(p, index, ...)    InterlockedCompareExchange((p)[index], __VA_ARGS__)
#define atomicExchange(p, index, ...)           InterlockedExchange((p)[index], __VA_ARGS__)
// A word of a buffer the GPU's atomics write (BufferDesc::gpuAtomics): a plain load here and on DXIL, which a fragment
// shader may do with no atomic; WGSL reaches such a buffer's words only through atomics.
#define atomicLoad(p, index)                    ((p)[index])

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
RWTexture2DArray<float4> getStorageSource(uint index) { return getStorageImage(index); }

#endif

#if !defined(RASM_WGSL)
// Only WebGPU reads these from other slots than getTexture's.
typealias BindlessRawTexture = BindlessTexture;
BindlessRawTexture getRawTexture(uint index)                    { return getTexture(index); }
BindlessTexture getMaterialTexture(uint index, uint slot)       { return getTexture(index); }
#endif

// rasm::PbrSlot, for getMaterialTexture.
static const uint SLOT_ALBEDO           = 0;
static const uint SLOT_METALLIC         = 1;
static const uint SLOT_NORMAL           = 3;
static const uint SLOT_OCCLUSION        = 4;
static const uint SLOT_EMISSIVE         = 5;

// The index buffer's value of an indexed draw's vertex, from SV_VertexID and the draw's base vertex (its record's
// vertexOffset). Slang gives SPIR-V and DXIL the value itself (D3D's SV_VertexID: VertexIndex - BaseVertex on SPIR-V);
// WGSL's vertex_index and MSL's [[vertex_id]] have the base vertex added, as Vulkan's VertexIndex has.
#if defined(RASM_WGSL) || defined(RASM_METAL)
#define getIndexValue(vertexId, vertexOffset)                   ((vertexId) - uint(vertexOffset))
#else
#define getIndexValue(vertexId, vertexOffset)                   (vertexId)
#endif

// How fast a value changes from one pixel to the next: fwidth, which Slang 2026.7 does not give MSL. The same sum of the
// two derivatives there.
#if defined(RASM_METAL)
#define pixelChange(x)                                          (abs(ddx(x)) + abs(ddy(x)))
#else
#define pixelChange(x)                                          fwidth(x)
#endif

#if !defined(RASM_WGSL)
// Group counters (groupshared) and their atomics: plain uints and HLSL's Interlocked functions here; WGSL's are atomic<u32>
// with functions of their own, so a counter is read and written through these forms on every target.
typealias GroupAtomic = uint;

#define groupAtomicLoad(x)                                      (x)
#define groupAtomicStore(x, value)                              ((x) = (value))
#define groupAtomicAdd(x, value)                                InterlockedAdd(x, value)
#define groupAtomicAddOut(x, value, original)                   InterlockedAdd(x, value, original)
#define groupAtomicMin(x, value)                                InterlockedMin(x, value)
#define groupAtomicMax(x, value)                                InterlockedMax(x, value)
#define groupAtomicOr(x, value)                                 InterlockedOr(x, value)

#define GROUP_UNIFORM(Type, name, shared, value)                Type name = (value)
#endif
// clang-format on
