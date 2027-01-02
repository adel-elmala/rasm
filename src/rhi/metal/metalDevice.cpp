#include "rhi/metal/metalDevice.h"
#include "rhi/metal/metalCommandBuffer.h"
#include "rhi/metal/metalSwapchain.h"
#include "rhi/metal/metalUtils.h"
#include "rhi/offscreenSwapchain.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <string>

namespace rasm::rhi
{
    namespace
    {
        // Metal's API validation and shader validation are turned on by environment variables read when the device is made;
        // one the user set stays as it is.
        constexpr const char *API_VALIDATION_VARIABLE = "MTL_DEBUG_LAYER";
        constexpr const char *SHADER_VALIDATION_VARIABLE = "MTL_SHADER_VALIDATION";
        constexpr uint32_t RESIDENCY_CAPACITY = 1024;
        constexpr uint64_t ZERO_CONSTANTS_BYTES = 64;
        // gpuPtr.slang's DrawConstants for draw indices 0 to DRAW_INDEX_COUNT - 1, a 16-byte slot each (the constant ring's
        // size): an indirect draw's records point buffer(1) at their own, so a draw slot's many records copy nothing.
        constexpr uint32_t DRAW_INDEX_COUNT = 65536;
        constexpr uint64_t DRAW_INDEX_BYTES = 16;
        // The bindless tables' buffer: gpuPtr.slang's BindlessTables (the two tables' addresses), then a resource ID per
        // texture slot, the storage images after them (STORAGE_IMAGE_HEAP_BASE in the shader), then one per sampler slot.
        constexpr uint32_t SAMPLER_SLOTS = 2048;
        constexpr uint64_t TEXTURE_TABLE_OFFSET = 256;
        constexpr uint64_t RESOURCE_ID_BYTES = sizeof(MTL::ResourceID);
        constexpr uint64_t SAMPLER_TABLE_OFFSET = TEXTURE_TABLE_OFFSET + uint64_t{MAX_BINDLESS_TEXTURES + MAX_BINDLESS_STORAGE_IMAGES} * RESOURCE_ID_BYTES;
        constexpr uint64_t BINDLESS_TABLES_BYTES = SAMPLER_TABLE_OFFSET + uint64_t{SAMPLER_SLOTS} * RESOURCE_ID_BYTES;
        constexpr uint64_t NANOSECONDS_PER_MILLISECOND = 1000000;
    }

    namespace
    {
        bool isAttachment(TextureUsage usage)
        {
            return usage == TextureUsage::COLOR_ATTACHMENT || usage == TextureUsage::DEPTH_STENCIL_ATTACHMENT || usage == TextureUsage::SAMPLED_COLOR_ATTACHMENT ||
                   usage == TextureUsage::SAMPLED_DEPTH_ATTACHMENT;
        }

        // Every texture may be read by shaders (sampled, inspected, resolved); attachments are render targets and storage
        // images are written.
        MTL::TextureUsage getTextureUsage(const TextureDesc &desc)
        {
            MTL::TextureUsage usage = MTL::TextureUsageShaderRead;
            if (isAttachment(desc.usage))
                usage |= MTL::TextureUsageRenderTarget;
            if (desc.usage == TextureUsage::STORAGE || desc.usage == TextureUsage::SAMPLED_STORAGE)
                usage |= MTL::TextureUsageShaderWrite;
            return usage;
        }

        // Private memory. Null after an error: Metal has no texture of the format.
        MTL::TextureDescriptor *newTextureDescriptor(const TextureDesc &desc)
        {
            const MTL::PixelFormat format = toMTLPixelFormat(desc.format);
            if (format == MTL::PixelFormatInvalid)
            {
                spdlog::error("Metal: the texture '{}' has a format Metal has no texture of ({}).", desc.name, static_cast<uint32_t>(desc.format));
                return nullptr;
            }
            const uint32_t samples = std::max(desc.samples, 1u);
            auto *textureDesc = MTL::TextureDescriptor::alloc()->init();
            textureDesc->setTextureType(desc.cube ? MTL::TextureTypeCube : (samples > 1 ? MTL::TextureType2DMultisample : MTL::TextureType2D));
            textureDesc->setPixelFormat(format);
            textureDesc->setWidth(desc.width);
            textureDesc->setHeight(desc.height);
            textureDesc->setMipmapLevelCount(getMipLevelCount(desc));
            textureDesc->setSampleCount(samples);
            textureDesc->setUsage(getTextureUsage(desc));
            textureDesc->setResourceOptions(MTL::ResourceStorageModePrivate | MTL::ResourceHazardTrackingModeUntracked);
            return textureDesc;
        }

        // Takes over the Metal texture, null when Metal failed to make it. An sRGB texture with an encoded view also has a
        // UNORM view of its bytes, which Apple GPUs make with no PixelFormatView usage.
        MetalTexture *finishTexture(const TextureDesc &desc, MTL::Texture *mtlTexture)
        {
            if (mtlTexture == nullptr)
            {
                spdlog::error("Metal: failed to create the texture '{}' ({}x{}).", desc.name, desc.width, desc.height);
                return nullptr;
            }
            mtlTexture->setLabel(toNSString(desc.name));
            auto *texture = new MetalTexture();
            texture->desc = desc;
            texture->mipLevels = getMipLevelCount(desc);
            texture->texture = mtlTexture;
            const MTL::PixelFormat encoded = desc.encodedView && !desc.cube ? getEncodedPixelFormat(mtlTexture->pixelFormat()) : MTL::PixelFormatInvalid;
            if (encoded != MTL::PixelFormatInvalid)
                texture->encodedTexture = mtlTexture->newTextureView(encoded);
            return texture;
        }

        MTL::SamplerAddressMode toAddressMode(AddressMode mode)
        {
            switch (mode)
            {
            case AddressMode::MIRRORED_REPEAT:
                return MTL::SamplerAddressModeMirrorRepeat;
            case AddressMode::CLAMP_TO_EDGE:
                return MTL::SamplerAddressModeClampToEdge;
            default:
                return MTL::SamplerAddressModeRepeat;
            }
        }

        MTL::PrimitiveType toPrimitiveType(PrimitiveTopology topology)
        {
            switch (topology)
            {
            case PrimitiveTopology::LINE_LIST:
                return MTL::PrimitiveTypeLine;
            case PrimitiveTopology::POINT_LIST:
                return MTL::PrimitiveTypePoint;
            case PrimitiveTopology::TRIANGLE_STRIP:
                return MTL::PrimitiveTypeTriangleStrip;
            case PrimitiveTopology::LINE_STRIP:
                return MTL::PrimitiveTypeLineStrip;
            default:
                return MTL::PrimitiveTypeTriangle;
            }
        }

        MTL::PrimitiveTopologyClass toTopologyClass(PrimitiveTopology topology)
        {
            switch (topology)
            {
            case PrimitiveTopology::LINE_LIST:
            case PrimitiveTopology::LINE_STRIP:
                return MTL::PrimitiveTopologyClassLine;
            case PrimitiveTopology::POINT_LIST:
                return MTL::PrimitiveTopologyClassPoint;
            default:
                return MTL::PrimitiveTopologyClassTriangle;
            }
        }

        // Vulkan's blend modes (VulkanDevice::createRasterPipeline), as D3D12's toBlendDesc: premultiplied alpha keeps
        // (1 - alpha) of the target, additive all of it; WEIGHTED, WEIGHTED_MOTION and ADDITIVE_COLOR blend their colors
        // differently.
        void setBlend(MTL4::RenderPipelineColorAttachmentDescriptor *attachment, BlendMode mode, uint32_t index)
        {
            if (mode == BlendMode::NONE)
            {
                attachment->setBlendingState(MTL4::BlendStateDisabled);
                return;
            }
            bool additive = mode == BlendMode::ADDITIVE;
            if (mode == BlendMode::WEIGHTED || mode == BlendMode::WEIGHTED_MOTION)
                additive = index != 1;
            if (mode == BlendMode::ADDITIVE_COLOR)
                additive = index == 0;
            const bool additiveColor = additive || (mode == BlendMode::WEIGHTED_MOTION && index == 1);
            attachment->setBlendingState(MTL4::BlendStateEnabled);
            attachment->setSourceRGBBlendFactor(MTL::BlendFactorOne);
            attachment->setDestinationRGBBlendFactor(additiveColor ? MTL::BlendFactorOne : MTL::BlendFactorOneMinusSourceAlpha);
            attachment->setRgbBlendOperation(MTL::BlendOperationAdd);
            attachment->setSourceAlphaBlendFactor(MTL::BlendFactorOne);
            attachment->setDestinationAlphaBlendFactor(additive ? MTL::BlendFactorOne : MTL::BlendFactorOneMinusSourceAlpha);
            attachment->setAlphaBlendOperation(MTL::BlendOperationAdd);
        }

        void setColorAttachments(MTL4::RenderPipelineColorAttachmentDescriptorArray *attachments, const PipelineDesc &desc)
        {
            const uint32_t colorCount = colorAttachmentCount(desc.colorAttachmentFormats);
            for (uint32_t i = 0; i < colorCount; ++i)
            {
                MTL4::RenderPipelineColorAttachmentDescriptor *attachment = attachments->object(i);
                attachment->setPixelFormat(toMTLPixelFormat(desc.colorAttachmentFormats[i]));
                setBlend(attachment, desc.blendMode, i);
            }
        }

        // Reversed-Z (GREATER_EQUAL). Metal 4 takes the depth format from the pass.
        MTL::DepthStencilState *newDepthState(MTL::Device *device, const PipelineDesc &desc)
        {
            const bool hasDepth = desc.depthStencilAttachmentFormat != Format::UNKNOWN;
            auto *depthDesc = MTL::DepthStencilDescriptor::alloc()->init();
            depthDesc->setDepthCompareFunction(hasDepth && desc.depthTest ? MTL::CompareFunctionGreaterEqual : MTL::CompareFunctionAlways);
            depthDesc->setDepthWriteEnabled(hasDepth && desc.depthWrite);
            MTL::DepthStencilState *state = device->newDepthStencilState(depthDesc);
            depthDesc->release();
            return state;
        }

        // The thread group a compute, task or mesh shader's MSL names in its first line (MSL_THREADGROUP).
        MTL::Size readThreadgroup(const std::vector<uint8_t> &code)
        {
            const size_t prefix = std::strlen(MSL_THREADGROUP);
            const std::string text(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(code.size(), 64)));
            if (text.compare(0, prefix, MSL_THREADGROUP) != 0)
                return MTL::Size(1, 1, 1);
            unsigned long x = 1;
            unsigned long y = 1;
            unsigned long z = 1;
            if (std::sscanf(text.c_str() + prefix, "%lu %lu %lu", &x, &y, &z) != 3)
                return MTL::Size(1, 1, 1);
            return MTL::Size(x, y, z);
        }

        void writeResourceID(MTL::Buffer *tables, uint64_t offset, MTL::ResourceID id)
        {
            std::memcpy(static_cast<uint8_t *>(tables->contents()) + offset, &id, sizeof(id));
        }

        MTL4::LibraryFunctionDescriptor *newFunctionDescriptor(const Shader *shader)
        {
            auto *function = MTL4::LibraryFunctionDescriptor::alloc()->init();
            function->setLibrary(static_cast<const MetalShader *>(shader)->library);
            function->setName(toNSString(shader->desc.entryPoint));
            return function;
        }
    }

    MetalDevice::~MetalDevice()
    {
        waitIdle();
        graphicsQueue.reset();
        if (residencySet != nullptr && queue != nullptr)
            queue->removeResidencySet(residencySet);
        if (zeroConstants != nullptr)
            zeroConstants->release();
        if (drawIndices != nullptr)
            drawIndices->release();
        if (bindlessTables != nullptr)
            bindlessTables->release();
        if (idleEvent != nullptr)
            idleEvent->release();
        if (commitOptions != nullptr)
            commitOptions->release();
        if (residencySet != nullptr)
            residencySet->release();
        if (compileOptions != nullptr)
            compileOptions->release();
        if (compiler != nullptr)
            compiler->release();
        if (queue != nullptr)
            queue->release();
        if (device != nullptr)
            device->release();
    }

    bool MetalDevice::initialize(const DeviceDesc &desc)
    {
        AutoreleaseScope scope;
        if (desc.enableValidation)
            setenv(API_VALIDATION_VARIABLE, "1", 0);
        if (desc.enableGpuValidation)
            setenv(SHADER_VALIDATION_VARIABLE, "1", 0);
        if (desc.window != nullptr)
            window = *desc.window;

        device = MTL::CreateSystemDefaultDevice();
        if (device == nullptr)
        {
            spdlog::error("Metal: this Mac has no Metal device.");
            return false;
        }
        if (!device->supportsFamily(MTL::GPUFamilyMetal4))
        {
            spdlog::error("Metal: the GPU '{}' has no Metal 4, which RASM's Metal backend needs (Apple silicon on macOS 26 or later). Use another backend, such as Vulkan.",
                          device->name()->utf8String());
            return false;
        }

        NS::Error *error = nullptr;
        queue = device->newMTL4CommandQueue();
        auto *residencyDesc = MTL::ResidencySetDescriptor::alloc()->init();
        residencyDesc->setInitialCapacity(RESIDENCY_CAPACITY);
        residencyDesc->setLabel(toNSString("RASM Resources"));
        residencySet = device->newResidencySet(residencyDesc, &error);
        residencyDesc->release();
        auto *compilerDesc = MTL4::CompilerDescriptor::alloc()->init();
        compiler = device->newCompiler(compilerDesc, &error);
        compilerDesc->release();
        if (queue == nullptr || residencySet == nullptr || compiler == nullptr)
        {
            spdlog::error("Metal: failed to make the queue, the residency set or the shader compiler: {}", getErrorText(error));
            return false;
        }
        queue->addResidencySet(residencySet);

        // Relaxed math with the fast functions, far faster than safe math (P49). Unlike Metal's default, fast math, it keeps
        // infs and NaNs, and the split positions keep their order of operations by themselves (renderSpace.slang).
        compileOptions = MTL::CompileOptions::alloc()->init();
        compileOptions->setLanguageVersion(MTL::LanguageVersion4_0);
        compileOptions->setMathMode(MTL::MathModeRelaxed);
        compileOptions->setMathFloatingPointFunctions(MTL::MathFloatingPointFunctionsFast);

        // A command buffer that fails on the GPU reports it to the commit's feedback, on a thread of Metal's.
        commitOptions = MTL4::CommitOptions::alloc()->init();
        // The handler holds its own reference to the flag: Metal may call it after the device is gone.
        commitOptions->addFeedbackHandler([failedFlag = failed](MTL4::CommitFeedback *feedback)
                                          {
            if (feedback->error() != nullptr)
            {
                spdlog::error("Metal: a command buffer failed on the GPU: {}", getErrorText(feedback->error()));
                *failedFlag = true;
            } });

        zeroConstants = device->newBuffer(ZERO_CONSTANTS_BYTES, MTL::ResourceStorageModeShared | MTL::ResourceHazardTrackingModeUntracked);
        idleEvent = device->newSharedEvent();
        if (zeroConstants == nullptr || idleEvent == nullptr)
            return false;
        std::memset(zeroConstants->contents(), 0, ZERO_CONSTANTS_BYTES);
        makeResident(zeroConstants);
        drawIndices = device->newBuffer(DRAW_INDEX_COUNT * DRAW_INDEX_BYTES, MTL::ResourceStorageModeShared | MTL::ResourceHazardTrackingModeUntracked);
        if (drawIndices == nullptr)
            return false;
        drawIndices->setLabel(toNSString("Draw Indices"));
        auto *entries = static_cast<uint8_t *>(drawIndices->contents());
        std::memset(entries, 0, DRAW_INDEX_COUNT * DRAW_INDEX_BYTES);
        for (uint32_t i = 0; i < DRAW_INDEX_COUNT; ++i)
            std::memcpy(entries + i * DRAW_INDEX_BYTES, &i, sizeof(i));
        makeResident(drawIndices);

        // A slot starts as 0; as with Vulkan's partly bound descriptors, a shader never reads a slot nothing was written to.
        bindlessTables = device->newBuffer(BINDLESS_TABLES_BYTES, MTL::ResourceStorageModeShared | MTL::ResourceHazardTrackingModeUntracked);
        if (bindlessTables == nullptr)
            return false;
        bindlessTables->setLabel(toNSString("Bindless Tables"));
        std::memset(bindlessTables->contents(), 0, BINDLESS_TABLES_BYTES);
        const uint64_t tableAddresses[2] = {bindlessTables->gpuAddress() + TEXTURE_TABLE_OFFSET, bindlessTables->gpuAddress() + SAMPLER_TABLE_OFFSET};
        std::memcpy(bindlessTables->contents(), tableAddresses, sizeof(tableAddresses));
        makeResident(bindlessTables);

        nanosecondsPerTick = 1.0e9 / static_cast<double>(std::max<uint64_t>(device->queryTimestampFrequency(), 1));
        // GpuPtr on MSL adds 32-bit byte offsets to a buffer's address, so a buffer shaders reach stays under 4 GiB.
        facts.maxStorageBufferBytes = std::min<uint64_t>(device->maxBufferLength(), uint64_t{1} << 32);
        // No draw count (MetalCommandBuffer::drawIndexedIndirectCount): the scene draws by draw slots, as on WebGPU.
        facts.indirectDrawCount = false;
        int64Atomics = device->supportsFamily(MTL::GPUFamilyApple9);
        graphicsQueue = std::make_unique<MetalQueue>(*this);
        spdlog::info("Metal: {}, Metal 4{}", device->name()->utf8String(), desc.enableValidation ? ", API validation on" : "");
        return true;
    }

    MTL::Device *MetalDevice::getMTLDevice() const
    {
        return device;
    }

    MTL4::CommandQueue *MetalDevice::getMTLQueue() const
    {
        return queue;
    }

    MTL4::CommitOptions *MetalDevice::getCommitOptions() const
    {
        return commitOptions;
    }

    uint64_t MetalDevice::getZeroConstants() const
    {
        return zeroConstants->gpuAddress();
    }

    // 0 past the table: the caller writes that draw's constants into a slot of its own.
    uint64_t MetalDevice::getDrawIndexConstants(uint32_t drawIndex) const
    {
        return drawIndex < DRAW_INDEX_COUNT ? drawIndices->gpuAddress() + drawIndex * DRAW_INDEX_BYTES : 0;
    }

    uint64_t MetalDevice::getBindlessTables() const
    {
        return bindlessTables->gpuAddress();
    }

    void MetalDevice::makeResident(const MTL::Allocation *allocation)
    {
        std::lock_guard<std::mutex> lock(residencyMutex);
        residencySet->addAllocation(allocation);
        residencyChanged = true;
    }

    void MetalDevice::makeNonResident(const MTL::Allocation *allocation)
    {
        std::lock_guard<std::mutex> lock(residencyMutex);
        residencySet->removeAllocation(allocation);
        residencyChanged = true;
    }

    void MetalDevice::commitResidency()
    {
        std::lock_guard<std::mutex> lock(residencyMutex);
        if (!residencyChanged)
            return;
        residencySet->commit();
        residencyChanged = false;
    }

    // Shared memory when the host writes or reads it, private otherwise. Metal 4 tracks no hazards: barriers order the work.
    Buffer *MetalDevice::createBuffer(const BufferDesc &desc)
    {
        AutoreleaseScope scope;
        const bool host = desc.hostVisible || desc.hostReadable;
        const MTL::ResourceOptions options = (host ? MTL::ResourceStorageModeShared : MTL::ResourceStorageModePrivate) | MTL::ResourceHazardTrackingModeUntracked;
        auto *buffer = new MetalBuffer();
        buffer->desc = desc;
        buffer->buffer = device->newBuffer(std::max<uint64_t>(desc.size, 4), options);
        if (buffer->buffer == nullptr)
        {
            spdlog::error("Metal: failed to create the buffer '{}' ({} bytes).", desc.name, desc.size);
            delete buffer;
            return nullptr;
        }
        buffer->buffer->setLabel(toNSString(desc.name));
        buffer->gpuReference = desc.usage == BufferUsage::TRANSFER ? 0 : buffer->buffer->gpuAddress();
        buffer->mapped = host;
        makeResident(buffer->buffer);
        return buffer;
    }

    Texture *MetalDevice::createTexture(const TextureDesc &desc)
    {
        AutoreleaseScope scope;
        MTL::TextureDescriptor *textureDesc = newTextureDescriptor(desc);
        if (textureDesc == nullptr)
            return nullptr;
        MTL::Texture *mtlTexture = device->newTexture(textureDesc);
        textureDesc->release();
        MetalTexture *texture = finishTexture(desc, mtlTexture);
        if (texture == nullptr)
            return nullptr;
        texture->memoryBytes = mtlTexture->allocatedSize();
        makeResident(mtlTexture);
        return texture;
    }

    MemoryRequirements MetalDevice::getTextureMemoryRequirements(const TextureDesc &desc)
    {
        AutoreleaseScope scope;
        MTL::TextureDescriptor *textureDesc = newTextureDescriptor(desc);
        if (textureDesc == nullptr)
            return {};
        const MTL::SizeAndAlign requirements = device->heapTextureSizeAndAlign(textureDesc);
        textureDesc->release();
        return {.size = requirements.size, .alignment = requirements.align};
    }

    // A placement heap: RASM picks each texture's offset. It is resident as a whole, so its textures need not be.
    Heap *MetalDevice::createHeap(uint64_t size, uint64_t /*alignment*/, uint32_t heapKind, const std::string &name)
    {
        AutoreleaseScope scope;
        auto *heapDesc = MTL::HeapDescriptor::alloc()->init();
        heapDesc->setType(MTL::HeapTypePlacement);
        heapDesc->setSize(size);
        heapDesc->setResourceOptions(MTL::ResourceStorageModePrivate | MTL::ResourceHazardTrackingModeUntracked);
        MTL::Heap *mtlHeap = device->newHeap(heapDesc);
        heapDesc->release();
        if (mtlHeap == nullptr)
        {
            spdlog::error("Metal: failed to allocate the heap '{}' of {} bytes.", name, size);
            return nullptr;
        }
        mtlHeap->setLabel(toNSString(name));
        makeResident(mtlHeap);
        auto *heap = new MetalHeap();
        heap->size = size;
        heap->heapKind = heapKind;
        heap->heap = mtlHeap;
        return heap;
    }

    // The texture does not own its memory: destroyTexture releases only the texture, and the heap outlives it.
    Texture *MetalDevice::createPlacedTexture(const TextureDesc &desc, Heap *heap, uint64_t offset)
    {
        AutoreleaseScope scope;
        MTL::TextureDescriptor *textureDesc = newTextureDescriptor(desc);
        if (textureDesc == nullptr)
            return nullptr;
        MTL::Texture *mtlTexture = static_cast<MetalHeap *>(heap)->heap->newTexture(textureDesc, offset);
        textureDesc->release();
        MetalTexture *texture = finishTexture(desc, mtlTexture);
        if (texture != nullptr)
            texture->placed = true;
        return texture;
    }

    // supportArgumentBuffers: the bindless sampler table holds the sampler by its resource ID, in a slot that a texture's
    // index carries in its high 16 bits (textureIndexBits), as D3D12's sampler heap slot.
    Sampler *MetalDevice::createSampler(const SamplerDesc &desc)
    {
        AutoreleaseScope scope;
        auto *samplerDesc = MTL::SamplerDescriptor::alloc()->init();
        samplerDesc->setMagFilter(desc.magFilter == Filter::LINEAR ? MTL::SamplerMinMagFilterLinear : MTL::SamplerMinMagFilterNearest);
        samplerDesc->setMinFilter(desc.minFilter == Filter::LINEAR ? MTL::SamplerMinMagFilterLinear : MTL::SamplerMinMagFilterNearest);
        samplerDesc->setMipFilter(desc.mipFilter == Filter::LINEAR ? MTL::SamplerMipFilterLinear : MTL::SamplerMipFilterNearest);
        samplerDesc->setSAddressMode(toAddressMode(desc.addressU));
        samplerDesc->setTAddressMode(toAddressMode(desc.addressV));
        samplerDesc->setRAddressMode(toAddressMode(desc.addressU));
        samplerDesc->setMaxAnisotropy(static_cast<NS::UInteger>(std::clamp(desc.maxAnisotropy, 1.0f, 16.0f)));
        samplerDesc->setSupportArgumentBuffers(true);
        samplerDesc->setLabel(toNSString(desc.name));
        auto *sampler = new MetalSampler();
        sampler->desc = desc;
        sampler->sampler = device->newSamplerState(samplerDesc);
        samplerDesc->release();
        if (sampler->sampler == nullptr)
        {
            spdlog::error("Metal: failed to create the sampler '{}'.", desc.name);
            delete sampler;
            return nullptr;
        }
        {
            std::lock_guard<std::mutex> lock(samplerMutex);
            if (!freeSamplerSlots.empty())
            {
                sampler->slot = freeSamplerSlots.back();
                freeSamplerSlots.pop_back();
            }
            else if (samplerSlotCount < SAMPLER_SLOTS)
            {
                sampler->slot = samplerSlotCount++;
            }
            else
            {
                spdlog::error("Metal: the sampler '{}' is one more than the {} the bindless sampler table holds.", desc.name, SAMPLER_SLOTS);
                sampler->sampler->release();
                delete sampler;
                return nullptr;
            }
        }
        sampler->textureIndexBits = sampler->slot << 16;
        writeResourceID(bindlessTables, SAMPLER_TABLE_OFFSET + sampler->slot * RESOURCE_ID_BYTES, sampler->sampler->gpuResourceID());
        return sampler;
    }

    // The code is MSL text (ShaderCompiler::Target::MSL); Metal's compiler checks it here, and its messages name the line.
    Shader *MetalDevice::createShader(const ShaderDesc &desc)
    {
        AutoreleaseScope scope;
        const std::string source(desc.code.begin(), desc.code.end());
        auto *libraryDesc = MTL4::LibraryDescriptor::alloc()->init();
        libraryDesc->setSource(toNSString(source));
        libraryDesc->setOptions(compileOptions);
        libraryDesc->setName(toNSString(desc.name));
        NS::Error *error = nullptr;
        MTL::Library *library = compiler->newLibrary(libraryDesc, &error);
        libraryDesc->release();
        if (library == nullptr)
        {
            spdlog::error("Metal: the shader '{}' ({}) did not compile: {}", desc.name, desc.entryPoint, getErrorText(error));
            return nullptr;
        }
        auto *shader = new MetalShader();
        shader->desc = desc;
        shader->library = library;
        shader->threadgroup = readThreadgroup(desc.code);
        return shader;
    }

    // Vulkan's pipeline state (VulkanDevice::createRasterPipeline): no vertex input (the shaders pull their vertices),
    // reversed-Z (newDepthState), counter-clockwise front faces (the command buffer sets the winding).
    Pipeline *MetalDevice::createGraphicsPipeline(const PipelineDesc &desc, Shader *vertexShader, Shader *fragmentShader, DescriptorSetLayout * /*layout*/)
    {
        AutoreleaseScope scope;
        auto *pipelineDesc = MTL4::RenderPipelineDescriptor::alloc()->init();
        pipelineDesc->setLabel(toNSString(desc.name));
        auto *vertexFunction = newFunctionDescriptor(vertexShader);
        pipelineDesc->setVertexFunctionDescriptor(vertexFunction);
        MTL4::LibraryFunctionDescriptor *fragmentFunction = fragmentShader != nullptr ? newFunctionDescriptor(fragmentShader) : nullptr;
        if (fragmentFunction != nullptr)
            pipelineDesc->setFragmentFunctionDescriptor(fragmentFunction);
        setColorAttachments(pipelineDesc->colorAttachments(), desc);
        pipelineDesc->setRasterSampleCount(std::max(desc.samples, 1u));
        pipelineDesc->setAlphaToCoverageState(desc.alphaToCoverage ? MTL4::AlphaToCoverageStateEnabled : MTL4::AlphaToCoverageStateDisabled);
        pipelineDesc->setInputPrimitiveTopology(toTopologyClass(desc.topology));

        NS::Error *error = nullptr;
        MTL::RenderPipelineState *state = compiler->newRenderPipelineState(pipelineDesc, nullptr, &error);
        pipelineDesc->release();
        vertexFunction->release();
        if (fragmentFunction != nullptr)
            fragmentFunction->release();
        if (state == nullptr)
        {
            spdlog::error("Metal: failed to create the pipeline '{}': {}", desc.name, getErrorText(error));
            return nullptr;
        }

        auto *pipeline = new MetalPipeline();
        pipeline->desc = desc;
        pipeline->render = state;
        pipeline->depthStencil = newDepthState(device, desc);
        pipeline->primitive = toPrimitiveType(desc.topology);
        return pipeline;
    }

    Pipeline *MetalDevice::createComputePipeline(const PipelineDesc &desc, Shader *computeShader, DescriptorSetLayout * /*layout*/)
    {
        AutoreleaseScope scope;
        auto *pipelineDesc = MTL4::ComputePipelineDescriptor::alloc()->init();
        pipelineDesc->setLabel(toNSString(desc.name));
        auto *function = newFunctionDescriptor(computeShader);
        pipelineDesc->setComputeFunctionDescriptor(function);
        NS::Error *error = nullptr;
        MTL::ComputePipelineState *state = compiler->newComputePipelineState(pipelineDesc, nullptr, &error);
        pipelineDesc->release();
        function->release();
        if (state == nullptr)
        {
            spdlog::error("Metal: failed to create the compute pipeline '{}': {}", desc.name, getErrorText(error));
            return nullptr;
        }
        auto *pipeline = new MetalPipeline();
        pipeline->desc = desc;
        pipeline->compute = state;
        pipeline->threadgroup = static_cast<MetalShader *>(computeShader)->threadgroup;
        return pipeline;
    }

    // A task shader (Metal's object shader), a mesh shader and a fragment shader with a graphics pipeline's state. The
    // payload's size and the mesh workgroups a task may launch are in the MSL Slang writes.
    Pipeline *MetalDevice::createMeshPipeline(const PipelineDesc &desc, Shader *taskShader, Shader *meshShader, Shader *fragmentShader, DescriptorSetLayout * /*layout*/)
    {
        AutoreleaseScope scope;
        auto *pipelineDesc = MTL4::MeshRenderPipelineDescriptor::alloc()->init();
        pipelineDesc->setLabel(toNSString(desc.name));
        auto *taskFunction = newFunctionDescriptor(taskShader);
        auto *meshFunction = newFunctionDescriptor(meshShader);
        auto *fragmentFunction = newFunctionDescriptor(fragmentShader);
        pipelineDesc->setObjectFunctionDescriptor(taskFunction);
        pipelineDesc->setMeshFunctionDescriptor(meshFunction);
        pipelineDesc->setFragmentFunctionDescriptor(fragmentFunction);
        setColorAttachments(pipelineDesc->colorAttachments(), desc);
        pipelineDesc->setRasterSampleCount(std::max(desc.samples, 1u));
        pipelineDesc->setAlphaToCoverageState(desc.alphaToCoverage ? MTL4::AlphaToCoverageStateEnabled : MTL4::AlphaToCoverageStateDisabled);

        NS::Error *error = nullptr;
        MTL::RenderPipelineState *state = compiler->newRenderPipelineState(pipelineDesc, nullptr, &error);
        pipelineDesc->release();
        taskFunction->release();
        meshFunction->release();
        fragmentFunction->release();
        if (state == nullptr)
        {
            spdlog::error("Metal: failed to create the mesh pipeline '{}': {}", desc.name, getErrorText(error));
            return nullptr;
        }
        auto *pipeline = new MetalPipeline();
        pipeline->desc = desc;
        pipeline->render = state;
        pipeline->depthStencil = newDepthState(device, desc);
        pipeline->taskThreadgroup = static_cast<MetalShader *>(taskShader)->threadgroup;
        pipeline->meshThreadgroup = static_cast<MetalShader *>(meshShader)->threadgroup;
        return pipeline;
    }

    DescriptorSetLayout *MetalDevice::createBindlessDescriptorSetLayout(const BindlessDescriptorSetLayoutDesc &desc)
    {
        auto *layout = new MetalDescriptorSetLayout();
        layout->desc = desc;
        return layout;
    }

    DescriptorPool *MetalDevice::createDescriptorPool(const DescriptorPoolDesc &desc)
    {
        auto *pool = new MetalDescriptorPool();
        pool->desc = desc;
        return pool;
    }

    DescriptorSet *MetalDevice::allocateDescriptorSet(const std::string &name, DescriptorPool * /*pool*/, DescriptorSetLayout *layout)
    {
        auto *descriptorSet = new MetalDescriptorSet();
        descriptorSet->name = name;
        descriptorSet->storageImageCount = layout->desc.storageImageCount;
        return descriptorSet;
    }

    // One queue: every command buffer records for it, as getQueue gives it for every queue type.
    CommandBuffer *MetalDevice::createCommandBuffer(QueueType /*queueType*/, const std::string &name)
    {
        auto *commandBuffer = new MetalCommandBuffer(*this, name);
        if (!commandBuffer->initialize())
        {
            delete commandBuffer;
            return nullptr;
        }
        return commandBuffer;
    }

    Fence *MetalDevice::createFence(uint64_t initialValue, const std::string &name)
    {
        AutoreleaseScope scope;
        auto *fence = new MetalFence();
        fence->event = device->newSharedEvent();
        if (fence->event == nullptr)
        {
            spdlog::error("Metal: failed to create the fence '{}'.", name);
            delete fence;
            return nullptr;
        }
        fence->event->setSignaledValue(initialValue);
        fence->event->setLabel(toNSString(name));
        return fence;
    }

    Swapchain *MetalDevice::createSwapchain(const SwapchainDesc &desc)
    {
        const NativeWindow *target = desc.window != nullptr ? desc.window : &window;
        if (target->type == NativeWindowType::NONE)
        {
            auto *swapchain = new OffscreenSwapchain(*this);
            if (!swapchain->initialize(desc))
            {
                delete swapchain;
                return nullptr;
            }
            return swapchain;
        }
        if (target->type != NativeWindowType::METAL || target->window == nullptr)
        {
            spdlog::error("Metal: a window is drawn into through its CAMetalLayer (NativeWindowType::METAL).");
            return nullptr;
        }
        auto *swapchain = new MetalSwapchain(*this, *target);
        if (!swapchain->initialize(desc))
        {
            delete swapchain;
            return nullptr;
        }
        return swapchain;
    }

    QueryPool *MetalDevice::createTimestampQueryPool(uint32_t count, const std::string &name)
    {
        AutoreleaseScope scope;
        auto *heapDesc = MTL4::CounterHeapDescriptor::alloc()->init();
        heapDesc->setType(MTL4::CounterHeapTypeTimestamp);
        heapDesc->setCount(count);
        NS::Error *error = nullptr;
        MTL4::CounterHeap *heap = device->newCounterHeap(heapDesc, &error);
        heapDesc->release();
        if (heap == nullptr)
        {
            spdlog::error("Metal: failed to create the timer '{}': {}", name, getErrorText(error));
            return nullptr;
        }
        heap->setLabel(toNSString(name));
        auto *pool = new MetalQueryPool();
        pool->count = count;
        pool->heap = heap;
        resetQueries(pool);
        return pool;
    }

    void MetalDevice::destroyBuffer(Buffer *buffer)
    {
        auto *metalBuffer = static_cast<MetalBuffer *>(buffer);
        if (metalBuffer->buffer != nullptr)
        {
            makeNonResident(metalBuffer->buffer);
            metalBuffer->buffer->release();
        }
        delete metalBuffer;
    }

    void MetalDevice::destroyTexture(Texture *texture)
    {
        auto *metalTexture = static_cast<MetalTexture *>(texture);
        for (MTL::Texture *view : metalTexture->storageViews)
        {
            if (view != nullptr)
                view->release();
        }
        if (metalTexture->encodedTexture != nullptr)
            metalTexture->encodedTexture->release();
        if (metalTexture->texture != nullptr)
        {
            if (!metalTexture->placed)
                makeNonResident(metalTexture->texture);
            metalTexture->texture->release();
        }
        delete metalTexture;
    }

    void MetalDevice::destroyHeap(Heap *heap)
    {
        auto *metalHeap = static_cast<MetalHeap *>(heap);
        makeNonResident(metalHeap->heap);
        metalHeap->heap->release();
        delete metalHeap;
    }

    void MetalDevice::destroySampler(Sampler *sampler)
    {
        auto *metalSampler = static_cast<MetalSampler *>(sampler);
        if (metalSampler->sampler != nullptr)
        {
            metalSampler->sampler->release();
            std::lock_guard<std::mutex> lock(samplerMutex);
            freeSamplerSlots.push_back(metalSampler->slot);
        }
        delete metalSampler;
    }

    void MetalDevice::destroyShader(Shader *shader)
    {
        auto *metalShader = static_cast<MetalShader *>(shader);
        if (metalShader->library != nullptr)
            metalShader->library->release();
        delete metalShader;
    }

    void MetalDevice::destroyPipeline(Pipeline *pipeline)
    {
        auto *metalPipeline = static_cast<MetalPipeline *>(pipeline);
        if (metalPipeline->render != nullptr)
            metalPipeline->render->release();
        if (metalPipeline->depthStencil != nullptr)
            metalPipeline->depthStencil->release();
        if (metalPipeline->compute != nullptr)
            metalPipeline->compute->release();
        delete metalPipeline;
    }

    void MetalDevice::destroyDescriptorSetLayout(DescriptorSetLayout *layout)
    {
        delete static_cast<MetalDescriptorSetLayout *>(layout);
    }

    void MetalDevice::destroyDescriptorPool(DescriptorPool *pool)
    {
        delete static_cast<MetalDescriptorPool *>(pool);
    }

    void MetalDevice::destroyDescriptorSet(DescriptorSet *descriptorSet)
    {
        delete static_cast<MetalDescriptorSet *>(descriptorSet);
    }

    void MetalDevice::destroyCommandBuffer(CommandBuffer *commandBuffer)
    {
        delete static_cast<MetalCommandBuffer *>(commandBuffer);
    }

    void MetalDevice::destroyFence(Fence *fence)
    {
        auto *metalFence = static_cast<MetalFence *>(fence);
        if (metalFence->event != nullptr)
            metalFence->event->release();
        delete metalFence;
    }

    void MetalDevice::destroySwapchain(Swapchain *swapchain)
    {
        delete swapchain;
    }

    void MetalDevice::destroyQueryPool(QueryPool *pool)
    {
        auto *metalPool = static_cast<MetalQueryPool *>(pool);
        if (metalPool->heap != nullptr)
            metalPool->heap->release();
        delete metalPool;
    }

    Queue *MetalDevice::getQueue(QueueType /*queueType*/)
    {
        return graphicsQueue.get();
    }

    bool MetalDevice::hasAsyncCompute() const
    {
        return false;
    }

    bool MetalDevice::hasTransferQueue() const
    {
        return false;
    }

    // Every GPU with Metal 4 has them (Apple7, the M1, on).
    bool MetalDevice::hasMeshShaders() const
    {
        return true;
    }

    bool MetalDevice::hasBufferInt64Atomics() const
    {
        return int64Atomics;
    }

    // Apple GPUs make 2D textures up to 16384 texels on a side.
    uint32_t MetalDevice::maxImageSize() const
    {
        return 16384;
    }

    bool MetalDevice::hasIndependentBlend() const
    {
        return true;
    }

    // A fragment shader that reads its sample's index ([[sample_id]], Slang's SV_SampleIndex) runs once per sample.
    bool MetalDevice::hasSampleRateShading() const
    {
        return true;
    }

    bool MetalDevice::hasTimestamps(QueueType /*queueType*/) const
    {
        return true;
    }

    // Shared memory: the bytes go straight to the buffer the GPU reads.
    bool MetalDevice::fillBuffer(Buffer *buffer, const void *data, size_t size, size_t offset)
    {
        auto *metalBuffer = static_cast<MetalBuffer *>(buffer);
        assert(offset + size <= metalBuffer->desc.size);
        if (!metalBuffer->mapped)
        {
            spdlog::error("Metal: fillBuffer on '{}', which the host does not fill (BufferDesc::hostVisible).", metalBuffer->desc.name);
            return false;
        }
        if (size > 0)
            std::memcpy(static_cast<uint8_t *>(metalBuffer->buffer->contents()) + offset, data, size);
        return true;
    }

    bool MetalDevice::readBuffer(Buffer *buffer, void *data, size_t size, size_t offset)
    {
        auto *metalBuffer = static_cast<MetalBuffer *>(buffer);
        assert(offset + size <= metalBuffer->desc.size);
        if (!metalBuffer->mapped)
        {
            spdlog::error("Metal: readBuffer on '{}', which the host does not read (BufferDesc::hostReadable).", metalBuffer->desc.name);
            return false;
        }
        if (size > 0)
            std::memcpy(data, static_cast<const uint8_t *>(metalBuffer->buffer->contents()) + offset, size);
        return true;
    }

    void MetalDevice::resetQueries(QueryPool *pool)
    {
        auto *metalPool = static_cast<MetalQueryPool *>(pool);
        metalPool->heap->invalidateCounterRange(NS::Range(0, pool->count));
    }

    // Nanoseconds since the first of the queries, as on Vulkan; false while that one is not written (an invalidated entry
    // reads 0). Metal leaves out a timestamp with no work since the one before it, as the end of a timer whose draws had no
    // fragments: it takes the time of the query before it in the pool. So a timer inside another one may read 0.
    bool MetalDevice::getTimestamps(QueryPool *pool, uint32_t firstQuery, uint32_t count, uint64_t *nanoseconds)
    {
        AutoreleaseScope scope;
        assert(firstQuery + count <= pool->count);
        if (count == 0)
            return true;
        NS::Data *data = static_cast<MetalQueryPool *>(pool)->heap->resolveCounterRange(NS::Range(firstQuery, count));
        if (data == nullptr || data->length() < count * sizeof(MTL4::TimestampHeapEntry))
            return false;
        const auto *entries = static_cast<const MTL4::TimestampHeapEntry *>(getDataBytes(data));
        if (entries[0].timestamp == 0)
            return false;
        uint64_t ticks = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (entries[i].timestamp != 0)
                ticks = entries[i].timestamp - std::min<uint64_t>(entries[i].timestamp, entries[0].timestamp);
            nanoseconds[i] = static_cast<uint64_t>(static_cast<double>(ticks) * nanosecondsPerTick);
        }
        return true;
    }

    // Sampled as a 2D texture with a linear filter, which RenderContext asks of a loaded texture's format. Apple GPUs
    // filter 32-bit floats only with the feature; BC is on every Apple silicon Mac.
    bool MetalDevice::supportsTextureFormat(Format format) const
    {
        switch (format)
        {
        case Format::BC4_UNORM:
        case Format::BC5_UNORM:
        case Format::BC7_UNORM:
        case Format::BC7_SRGB:
            return device->supportsBCTextureCompression();
        case Format::R32_SFLOAT:
        case Format::R32G32_SFLOAT:
        case Format::R32G32B32A32_SFLOAT:
            return device->supports32BitFloatFiltering();
        default:
            return toMTLPixelFormat(format) != MTL::PixelFormatInvalid;
        }
    }

    uint32_t MetalDevice::supportedSampleCounts() const
    {
        uint32_t counts = 1;
        for (const uint32_t samples : {2u, 4u, 8u})
        {
            if (device->supportsTextureSampleCount(samples))
                counts |= samples;
        }
        return counts;
    }

    uint32_t MetalDevice::maxBindlessTextures() const
    {
        return MAX_BINDLESS_TEXTURES;
    }

    // Textures are filled through the staging ring (Texture::hostCopy is never set).
    bool MetalDevice::fillTexture(Texture * /*texture*/, const TextureLevel * /*levels*/, uint32_t /*levelCount*/)
    {
        spdlog::error("Metal: fillTexture: textures are filled through the staging ring on Metal.");
        return false;
    }

    // The texture's resource ID in its slot; the shader takes the sampler from the index's high bits (textureIndexBits).
    void MetalDevice::updateBindlessTexture(DescriptorSet * /*descriptorSet*/, uint32_t slot, Texture *texture, Sampler * /*sampler*/)
    {
        assert(slot < MAX_BINDLESS_TEXTURES);
        writeResourceID(bindlessTables, TEXTURE_TABLE_OFFSET + slot * RESOURCE_ID_BYTES, static_cast<MetalTexture *>(texture)->texture->gpuResourceID());
    }

    // One mip of every layer, as a 2D array (getStorageImage's RWTexture2DArray), after the textures' slots. The view is
    // the texture's: it is made once and released with it.
    void MetalDevice::updateBindlessStorageImage(DescriptorSet * /*descriptorSet*/, uint32_t slot, Texture *texture, uint32_t mip)
    {
        auto *metalTexture = static_cast<MetalTexture *>(texture);
        assert(texture->desc.usage == TextureUsage::SAMPLED_STORAGE && mip < texture->mipLevels && slot < MAX_BINDLESS_STORAGE_IMAGES);
        if (metalTexture->storageViews.size() < texture->mipLevels)
            metalTexture->storageViews.resize(texture->mipLevels, nullptr);
        if (metalTexture->storageViews[mip] == nullptr)
        {
            AutoreleaseScope scope;
            const NS::UInteger layers = texture->desc.cube ? CUBE_FACES : 1;
            metalTexture->storageViews[mip] = metalTexture->texture->newTextureView(metalTexture->texture->pixelFormat(), MTL::TextureType2DArray, NS::Range(mip, 1), NS::Range(0, layers));
            if (metalTexture->storageViews[mip] == nullptr)
            {
                // The slot may hold a destroyed texture's view: it is cleared, so a dispatch never writes through it.
                spdlog::error("Metal: failed to make mip {} of the texture '{}' a storage image.", mip, texture->desc.name);
                writeResourceID(bindlessTables, TEXTURE_TABLE_OFFSET + (MAX_BINDLESS_TEXTURES + slot) * RESOURCE_ID_BYTES, MTL::ResourceID{0});
                return;
            }
        }
        writeResourceID(bindlessTables, TEXTURE_TABLE_OFFSET + (MAX_BINDLESS_TEXTURES + slot) * RESOURCE_ID_BYTES, metalTexture->storageViews[mip]->gpuResourceID());
    }

    // The timeout is in nanoseconds, as Vulkan's; Metal waits in milliseconds.
    bool MetalDevice::waitForFence(Fence *fence, uint64_t value, uint64_t timeout)
    {
        MTL::SharedEvent *event = static_cast<MetalFence *>(fence)->event;
        if (event->signaledValue() >= value)
            return !*failed;
        const uint64_t milliseconds = timeout == UINT64_MAX ? UINT64_MAX : (timeout + NANOSECONDS_PER_MILLISECOND - 1) / NANOSECONDS_PER_MILLISECOND;
        if (!event->waitUntilSignaledValue(value, milliseconds))
        {
            if (timeout == UINT64_MAX)
                spdlog::error("Metal: a wait for fence value {} failed.", value);
            return false;
        }
        return !*failed;
    }

    uint64_t MetalDevice::getFenceValue(Fence *fence)
    {
        return static_cast<MetalFence *>(fence)->event->signaledValue();
    }

    // Metal gives no budget of its own: the working set it recommends, and what the device has allocated.
    VRAMStats MetalDevice::queryVRAMStats()
    {
        const uint64_t allocated = device->currentAllocatedSize();
        return {.vramBudget = device->recommendedMaxWorkingSetSize(), .vramUsage = allocated, .vramAllocated = allocated};
    }

    void MetalDevice::waitIdle()
    {
        if (queue == nullptr || idleEvent == nullptr)
            return;
        queue->signalEvent(idleEvent, ++idleValue);
        idleEvent->waitUntilSignaledValue(idleValue, UINT64_MAX);
    }

    std::unique_ptr<Device> createMetalDevice(const DeviceDesc &desc)
    {
        auto device = std::make_unique<MetalDevice>();
        if (!device->initialize(desc))
            return nullptr;
        return device;
    }
}
