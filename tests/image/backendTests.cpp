#include "backendTests.h"

#include "rasm/render/renderContext.h"

#include "core/threadClock.h"
#include "renderer/shaderCompiler.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <objc/message.h>
#include <objc/runtime.h>
#endif

namespace
{
    // A full-screen triangle, as the tone-map pass draws one. Its color tells the image's orientation, the push
    // constants and the blend apart: red grows to the right, green down (uv v = 0 is the top row), blue rings around the
    // centre, a white disc in the top-left quarter, and the alpha grows to the right, blended premultiplied over the
    // clear color. Push constants are 16 bytes on every backend: one float4, a tint.
    constexpr const char *FULLSCREEN_SHADER = R"(
struct TestPushConstants
{
    float4 tint;
};

[[vk::push_constant]]
ConstantBuffer<TestPushConstants> pc;

struct VSOutput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

[shader("vertex")]
VSOutput vertMain(uint vertexID : SV_VertexID)
{
    VSOutput output;
    output.uv  = float2((vertexID << 1) & 2, vertexID & 2);
    output.pos = float4(output.uv.x * 2.0 - 1.0, 1.0 - output.uv.y * 2.0, 0.0, 1.0);
    return output;
}

[shader("fragment")]
float4 fragMain(VSOutput input) : SV_TARGET
{
    float2 uv = input.uv;
    float3 color = float3(uv.x, uv.y, 0.5 + 0.5 * cos(length(uv - 0.5) * 20.0));
    if (length((uv - float2(0.25, 0.25)) * float2(16.0 / 9.0, 1.0)) < 0.1)
        color = float3(1.0);
    float alpha = 0.25 + 0.75 * uv.x;
    return float4(color * pc.tint.rgb * alpha, alpha * pc.tint.a);
}
)";

    // The bindless tests: textures through getTexture, and a compute pass that writes a storage image through
    // getStorageImage, then a pass that reads its texels back one to four pixels (bindless textures, development plan,
    // phase 6). No pixel centre falls on a texel's edge, so nearest sampling picks the same texel on every GPU.
    constexpr const char *TEXTURE_SHADER = R"(
#include "gpuPtr.slang"

struct TexturePushConstants
{
    uint first;     // TEXTURE: the checker; STORAGE: the storage image's bindless index (sampled) or slot (written)
    uint second;    // TEXTURE: the corners
    uint width;     // STORAGE: the storage image's size
    uint height;
};

[[vk::push_constant]]
ConstantBuffer<TexturePushConstants> pc;

struct VSOutput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

[shader("vertex")]
VSOutput vertMain(uint vertexID : SV_VertexID)
{
    VSOutput output;
    output.uv  = float2((vertexID << 1) & 2, vertexID & 2);
    output.pos = float4(output.uv.x * 2.0 - 1.0, 1.0 - output.uv.y * 2.0, 0.0, 1.0);
    return output;
}

// The left half: the 4 x 4 checker twice each way (its sampler repeats). The right half: the 2 x 2 corners in a 4 x 4
// grid of cells, each sampled at one point: a texel's centre (0.25, 0.75), between two texels (0.5: the two blended
// half and half) or past the edge (1.25: clamped to the last texel). GPUs round a sample's weights to different
// precisions, so the test samples only where the weights are 0, 0.5 or 1, which every GPU gets the same.
[shader("fragment")]
float4 textureMain(VSOutput input) : SV_TARGET
{
    float2 uv = input.uv;
    if (uv.x < 0.5)
        return getTexture(pc.first).SampleLevel(float2(uv.x * 4.0, uv.y * 2.0), 0.0);
    float2 cell = min(floor(float2((uv.x - 0.5) * 2.0, uv.y) * 4.0), 3.0);
    float2 at = 0.25 + cell * 0.25 + step(2.5, cell) * 0.25;
    return getTexture(pc.second).SampleLevel(at, 0.0);
}

[shader("fragment")]
float4 storageMain(VSOutput input) : SV_TARGET
{
    return getTexture(pc.first).Load(int3(int2(input.pos.xy) / 4, 0));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void storageWriteMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= pc.width || id.y >= pc.height)
        return;
    float2 uv = (float2(id.xy) + 0.5) / float2(pc.width, pc.height);
    float rings = 0.5 + 0.5 * cos(length(uv - 0.5) * 30.0);
    float4 color = float4(uv.x, rings, uv.y, 1.0);
    if ((id.x / 8 + id.y / 8) % 2 == 0)
        color.rgb *= 0.5;
    getStorageImage(pc.first)[uint3(id.xy, 0)] = color;
}
)";

    constexpr glm::vec4 CLEAR_COLOR(0.2f, 0.4f, 0.8f, 1.0f); // linear
    constexpr glm::vec4 TINT(1.0f, 0.9f, 0.8f, 1.0f);
    constexpr uint32_t STORAGE_SCALE = 4; // window pixels per storage texel, each way
    constexpr uint32_t STORAGE_GROUP = 8; // storageWriteMain's numthreads

    // RGBA8 UNORM texels, rows from the top: a 4 x 4 checker of four colors, and four corners.
    constexpr uint8_t CHECKER_TEXELS[4 * 4 * 4] = {
        255, 0, 0, 255, 255, 255, 255, 255, 0, 160, 0, 255, 255, 255, 255, 255,
        255, 255, 255, 255, 0, 0, 255, 255, 255, 255, 255, 255, 255, 200, 0, 255,
        0, 160, 0, 255, 255, 255, 255, 255, 255, 0, 0, 255, 255, 255, 255, 255,
        255, 255, 255, 255, 255, 200, 0, 255, 255, 255, 255, 255, 0, 0, 255, 255};
    constexpr uint8_t CORNER_TEXELS[2 * 2 * 4] = {
        255, 0, 0, 255, 0, 255, 0, 255,
        0, 0, 255, 255, 255, 255, 0, 255};

    struct TestPushConstants
    {
        uint32_t first = 0;
        uint32_t second = 0;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    // What a scene draws with: its pipelines, its textures and what the shaders are given.
    struct TestObjects
    {
        rasm::PipelineHandle pipeline;
        rasm::PipelineHandle compute;
        rasm::TextureHandle textures[2];
        uint32_t textureCount = 0;
        TestPushConstants pushConstants;
    };

#if defined(_WIN32)
    LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    // A window that is never shown, so a test presents through the backend's real swapchain without opening one.
    struct HiddenWindow
    {
        HWND handle = nullptr;

        bool create(uint32_t width, uint32_t height)
        {
            const HINSTANCE instance = GetModuleHandleW(nullptr);
            WNDCLASSEXW windowClass = {.cbSize = sizeof(WNDCLASSEXW), .lpfnWndProc = windowProc, .hInstance = instance, .lpszClassName = L"RasmImageTestWindow"};
            RegisterClassExW(&windowClass);
            RECT rect = {0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
            AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
            handle = CreateWindowExW(0, L"RasmImageTestWindow", L"rasm_image_tests", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
                                     nullptr, nullptr, instance, nullptr);
            return handle != nullptr;
        }

        void pump() const
        {
            MSG message = {};
            while (PeekMessageW(&message, handle, 0, 0, PM_REMOVE))
                DispatchMessageW(&message);
        }

        ~HiddenWindow()
        {
            if (handle != nullptr)
                DestroyWindow(handle);
        }
    };
#elif defined(__APPLE__)
    // A CAMetalLayer in no window, made through the Objective-C runtime: its drawables are made and presented as a
    // window's are, and nothing shows.
    struct HiddenLayer
    {
        id handle = nullptr;

        bool create()
        {
            Class layerClass = objc_getClass("CAMetalLayer");
            if (layerClass == nullptr)
                return false;
            id layer = reinterpret_cast<id (*)(Class, SEL)>(objc_msgSend)(layerClass, sel_registerName("alloc"));
            handle = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(layer, sel_registerName("init"));
            return handle != nullptr;
        }

        ~HiddenLayer()
        {
            if (handle != nullptr)
                reinterpret_cast<void (*)(id, SEL)>(objc_msgSend)(handle, sel_registerName("release"));
        }
    };
#endif

    rasm::ShaderHandle compileShader(rasm::ShaderCompiler &compiler, rasm::RenderContext &context, const char *source, const char *file, rasm::ShaderType type, const char *entryPoint)
    {
        const char *suffix = type == rasm::ShaderType::VERTEX ? ".vert" : type == rasm::ShaderType::COMPUTE ? ".comp"
                                                                                                            : ".frag";
        auto compiled = compiler.compileFromString(source, std::string(file) + suffix + ".slang", entryPoint);
        if (compiled.code.empty())
        {
            std::printf("The backend test's shader (%s) did not compile.\n", entryPoint);
            return {};
        }
        return context.createShader({.name = std::string("Backend Test") + suffix, .type = type, .entryPoint = entryPoint, .code = std::move(compiled.code)});
    }

    rasm::PipelineHandle createDrawPipeline(rasm::RenderContext &context, rasm::Format format, rasm::ShaderHandle vertex, rasm::ShaderHandle fragment, rasm::BlendMode blend)
    {
        rasm::PipelineDesc desc = {.name = "Backend Test",
                                   .vertexShader = vertex,
                                   .fragmentShader = fragment,
                                   .descriptorSetLayout = context.getBindlessDescriptorSetLayout(),
                                   .blendMode = blend,
                                   .depthWrite = false,
                                   .depthTest = false};
        desc.colorAttachmentFormats[0] = format;
        return context.createPipeline(desc);
    }

    // The scene's shaders, pipelines and textures. The textures' fills go with the first submit, before its draws.
    bool createTestObjects(rasm::RenderContext &context, const BackendRun &run, rasm::Format format, TestObjects &objects)
    {
        if (run.scene != BackendScene::FULLSCREEN && run.scene != BackendScene::TEXTURE && run.scene != BackendScene::STORAGE)
            return true;
        rasm::ShaderCompiler compiler;
        const auto target = run.backend == rasm::Backend::DX12     ? rasm::ShaderCompiler::Target::DXIL
                            : run.backend == rasm::Backend::WEBGPU ? rasm::ShaderCompiler::Target::WGSL
                            : run.backend == rasm::Backend::METAL  ? rasm::ShaderCompiler::Target::MSL
                                                                   : rasm::ShaderCompiler::Target::SPIRV;
        if (!compiler.initialize(target, run.shaderDir, "", 1))
            return false;
        if (run.scene == BackendScene::FULLSCREEN)
        {
            const rasm::ShaderHandle vertex = compileShader(compiler, context, FULLSCREEN_SHADER, "backend_fullscreen", rasm::ShaderType::VERTEX, "vertMain");
            const rasm::ShaderHandle fragment = compileShader(compiler, context, FULLSCREEN_SHADER, "backend_fullscreen", rasm::ShaderType::FRAGMENT, "fragMain");
            compiler.shutdown();
            if (!vertex.isValid() || !fragment.isValid())
                return false;
            objects.pipeline = createDrawPipeline(context, format, vertex, fragment, rasm::BlendMode::PREMULTIPLIED_ALPHA);
            return objects.pipeline.isValid();
        }

        const bool storage = run.scene == BackendScene::STORAGE;
        const rasm::ShaderHandle vertex = compileShader(compiler, context, TEXTURE_SHADER, "backend_texture", rasm::ShaderType::VERTEX, "vertMain");
        const rasm::ShaderHandle fragment = compileShader(compiler, context, TEXTURE_SHADER, "backend_texture", rasm::ShaderType::FRAGMENT, storage ? "storageMain" : "textureMain");
        const rasm::ShaderHandle compute = storage ? compileShader(compiler, context, TEXTURE_SHADER, "backend_texture", rasm::ShaderType::COMPUTE, "storageWriteMain") : rasm::ShaderHandle();
        compiler.shutdown();
        if (!vertex.isValid() || !fragment.isValid() || (storage && !compute.isValid()))
            return false;
        objects.pipeline = createDrawPipeline(context, format, vertex, fragment, rasm::BlendMode::NONE);
        if (!objects.pipeline.isValid())
            return false;
        const rasm::DescriptorSetHandle bindlessSet = context.getBindlessDescriptorSet();
        if (storage)
        {
            objects.compute = context.createPipeline({.name = "Backend Test Storage", .computeShader = compute, .descriptorSetLayout = context.getBindlessDescriptorSetLayout()});
            const uint32_t width = run.width / STORAGE_SCALE;
            const uint32_t height = run.height / STORAGE_SCALE;
            objects.textures[0] = context.createTexture({.name = "Backend Test Storage", .width = width, .height = height, .format = rasm::Format::R16G16B16A16_SFLOAT, .usage = rasm::TextureUsage::SAMPLED_STORAGE});
            objects.textureCount = 1;
            objects.pushConstants = {.first = 0, .width = width, .height = height};
            return objects.compute.isValid() && objects.textures[0].isValid() && context.updateBindlessStorageImage(bindlessSet, 0, objects.textures[0], 0) &&
                   context.updateBindlessDescriptorSet(bindlessSet, objects.textures[0], rasm::SamplerType::NEAREST_CLAMP) != UINT32_MAX;
        }

        objects.textures[0] = context.createTexture({.name = "Backend Test Checker", .width = 4, .height = 4, .format = rasm::Format::R8G8B8A8_UNORM});
        objects.textures[1] = context.createTexture({.name = "Backend Test Corners", .width = 2, .height = 2, .format = rasm::Format::R8G8B8A8_UNORM});
        objects.textureCount = 2;
        if (!objects.textures[0].isValid() || !objects.textures[1].isValid() || !context.fillTexture(objects.textures[0], CHECKER_TEXELS) || !context.fillTexture(objects.textures[1], CORNER_TEXELS))
            return false;
        // At least its texels, on every backend: a tile streamer's budget counts them (D86).
        if (context.getTextureMemoryBytes(objects.textures[0]) < sizeof(CHECKER_TEXELS))
        {
            std::fprintf(stderr, "error: the checker texture reports %llu bytes of memory.\n", static_cast<unsigned long long>(context.getTextureMemoryBytes(objects.textures[0])));
            return false;
        }
        objects.pushConstants.first = context.updateBindlessDescriptorSet(bindlessSet, objects.textures[0], rasm::SamplerType::NEAREST_REPEAT);
        objects.pushConstants.second = context.updateBindlessDescriptorSet(bindlessSet, objects.textures[1], rasm::SamplerType::LINEAR_CLAMP);
        return objects.pushConstants.first != UINT32_MAX && objects.pushConstants.second != UINT32_MAX;
    }

    // The storage image written by compute, then readable by the draw (STORAGE).
    bool writeStorageImage(rasm::RenderContext &context, const rasm::CommandBufferHandle &commandBuffer, const TestObjects &objects)
    {
        const rasm::DescriptorSetHandle bindlessSet = context.getBindlessDescriptorSet();
        const uint32_t slot = 0;
        bool ok = context.transitionImageLayout(commandBuffer, objects.textures[0], rasm::TextureUsage::STORAGE, true);
        context.setPassTextures(commandBuffer, nullptr, 0);
        context.addPassStorageImages(commandBuffer, bindlessSet, &slot, 1);
        context.bindPipeline(commandBuffer, objects.compute);
        context.bindDescriptorSet(commandBuffer, objects.compute, bindlessSet, 0);
        context.pushConstants(commandBuffer, objects.compute, &objects.pushConstants, sizeof(objects.pushConstants));
        context.dispatch(commandBuffer, (objects.pushConstants.width + STORAGE_GROUP - 1) / STORAGE_GROUP, (objects.pushConstants.height + STORAGE_GROUP - 1) / STORAGE_GROUP);
        return ok && context.transitionImageLayout(commandBuffer, objects.textures[0], rasm::TextureUsage::SAMPLED);
    }

    // Every object of the context goes before it, so neither backend reports one left over on a failure.
    bool endBackendTest(rasm::RenderContext &context, bool ok)
    {
        context.cleanup();
        return ok;
    }

    // The images' bytes as RGBA, whatever the swapchain's channel order.
    void toRgba(rasm::Format format, std::vector<uint8_t> &pixels)
    {
        if (format != rasm::Format::B8G8R8A8_SRGB && format != rasm::Format::B8G8R8A8_UNORM)
            return;
        for (size_t i = 0; i + 3 < pixels.size(); i += 4)
            std::swap(pixels[i], pixels[i + 2]);
    }
}

bool backendWindowsWork()
{
#if defined(_WIN32) || defined(__APPLE__)
    return true;
#else
    return false;
#endif
}

// The frames go as a renderer's do: two in flight, each waiting for its slot's last submit, then acquire, record,
// submit and present. The last frame is copied back before it is presented.
bool renderBackendTest(const BackendRun &run, rasm::ReadbackImage &image, BackendStats *stats)
{
    rasm::Window window = {.pixelWidth = run.width, .pixelHeight = run.height};
#if defined(_WIN32)
    HiddenWindow hidden;
    if (run.window)
    {
        if (!hidden.create(run.width, run.height))
        {
            std::printf("The hidden window was not made.\n");
            return false;
        }
        window.native = {.type = rasm::NativeWindowType::WINDOWS, .display = GetModuleHandleW(nullptr), .window = hidden.handle, .pixelWidth = run.width, .pixelHeight = run.height};
    }
#elif defined(__APPLE__)
    HiddenLayer hidden;
    if (run.window)
    {
        if (!hidden.create())
        {
            std::printf("The hidden layer was not made.\n");
            return false;
        }
        window.native = {.type = rasm::NativeWindowType::METAL, .window = hidden.handle, .pixelWidth = run.width, .pixelHeight = run.height};
    }
#else
    if (run.window)
        return false;
#endif

    rasm::RenderContext context;
    if (!context.initialize({.backend = run.backend,
                             .appName = "rasm_image_tests",
                             .window = &window,
                             .headless = !run.window,
                             .enableValidation = run.validation,
                             .transferQueue = false,
                             .cacheDir = "",
                             .presentMode = run.presentMode}))
    {
        std::printf("The render context did not start.\n");
        return false;
    }

    const rasm::Format format = context.getSwapchainImageFormat();
    TestObjects objects;
    if (!createTestObjects(context, run, format, objects))
    {
        std::printf("The backend test's shaders, pipelines or textures were not made.\n");
        return endBackendTest(context, false);
    }

    const uint64_t bytes = uint64_t{4} * run.width * run.height;
    const rasm::BufferHandle readback = context.createBuffer({.name = "Backend Test Readback", .usage = rasm::BufferUsage::TRANSFER, .size = bytes, .hostVisible = true, .hostReadable = true});
    const rasm::FenceHandle fence = context.createFence("Backend Test Fence");
    rasm::CommandBufferHandle commandBuffers[rasm::MAX_FRAMES_IN_FLIGHT];
    rasm::QueryPoolHandle timers[rasm::MAX_FRAMES_IN_FLIGHT];
    uint64_t slotValues[rasm::MAX_FRAMES_IN_FLIGHT] = {};
    for (uint32_t i = 0; i < rasm::MAX_FRAMES_IN_FLIGHT; ++i)
    {
        commandBuffers[i] = context.createCommandBuffer("Backend Test Frame " + std::to_string(i));
        if (stats != nullptr)
            timers[i] = context.createTimestampQueryPool("Backend Test Timer " + std::to_string(i), 2);
        if (!commandBuffers[i].isValid() || (stats != nullptr && !timers[i].isValid()))
            return endBackendTest(context, false);
    }
    if (!readback.isValid() || !fence.isValid())
        return endBackendTest(context, false);

    const double ticksPerMs = rasm::getThreadCpuTicksPerMs();
    uint64_t fenceValue = 0;
    bool ok = true;
    for (uint32_t frame = 0; frame < run.frames && ok; ++frame)
    {
        const auto start = std::chrono::steady_clock::now();
        const uint64_t startTicks = rasm::getThreadCpuTicks();
        context.takeCpuWaitMs();
#if defined(_WIN32)
        if (run.window)
            hidden.pump();
#endif
        const uint32_t slot = frame % rasm::MAX_FRAMES_IN_FLIGHT;
        const rasm::CommandBufferHandle commandBuffer = commandBuffers[slot];
        ok = context.waitForFence(fence, slotValues[slot]);
        // The slot's last frame is done: its GPU time is known.
        float gpuMs = 0.0f;
        uint64_t nanoseconds[2] = {};
        const bool timed = stats != nullptr && slotValues[slot] > 0 && context.getTimestamps(timers[slot], 0, 2, nanoseconds);
        if (timed)
            gpuMs = static_cast<float>(static_cast<double>(nanoseconds[1] - nanoseconds[0]) * 1.0e-6);
        if (stats != nullptr)
            context.resetQueries(timers[slot]);

        context.beginSwapchainFrame();
        uint32_t imageIndex = 0;
        const rasm::SwapchainStatus acquired = context.acquireNextImage(imageIndex);
        ok = ok && (acquired == rasm::SwapchainStatus::OK || acquired == rasm::SwapchainStatus::SUBOPTIMAL);
        if (!ok)
            break;
        const rasm::TextureHandle target = context.getSwapchainImages()[imageIndex];
        const bool last = frame + 1 == run.frames;

        ok = context.beginCommandBuffer(commandBuffer);
        if (stats != nullptr)
            context.writeTimestamp(commandBuffer, timers[slot], 0);
        if (ok && objects.compute.isValid())
            ok = writeStorageImage(context, commandBuffer, objects);
        ok = ok && context.transitionImageLayout(commandBuffer, target, rasm::TextureUsage::COLOR_ATTACHMENT, true);
        ok = ok && context.beginRendering(commandBuffer, &target, 1, {}, CLEAR_COLOR);
        if (ok && objects.pipeline.isValid())
        {
            context.setViewport(commandBuffer, 0.0f, 0.0f, static_cast<float>(run.width), static_cast<float>(run.height));
            context.setScissor(commandBuffer, 0, 0, run.width, run.height);
            context.setCullMode(commandBuffer, rasm::CullMode::NONE);
            context.setPassTextures(commandBuffer, objects.textures, objects.textureCount);
            context.bindPipeline(commandBuffer, objects.pipeline);
            if (run.scene == BackendScene::FULLSCREEN)
            {
                context.pushConstants(commandBuffer, objects.pipeline, &TINT, sizeof(TINT));
            }
            else
            {
                context.bindDescriptorSet(commandBuffer, objects.pipeline, context.getBindlessDescriptorSet(), 0);
                TestPushConstants pushConstants = objects.pushConstants;
                if (run.scene == BackendScene::STORAGE)
                    pushConstants.first = context.getBindlessTextureIndex(objects.textures[0]);
                context.pushConstants(commandBuffer, objects.pipeline, &pushConstants, sizeof(pushConstants));
            }
            context.draw(commandBuffer, 3);
        }
        ok = ok && context.endRendering(commandBuffer);
        if (last)
            ok = ok && context.copyTextureToBuffer(commandBuffer, target, 0, 0, readback);
        // An offscreen image is never presented, as the renderer's headless frames show.
        if (run.window)
            ok = ok && context.transitionImageLayout(commandBuffer, target, rasm::TextureUsage::PRESENT_SRC);
        if (stats != nullptr)
            context.writeTimestamp(commandBuffer, timers[slot], 1);
        ok = ok && context.endCommandBuffer(commandBuffer);
        slotValues[slot] = ++fenceValue;
        ok = ok && context.submit({.commandBuffers = &commandBuffer,
                                   .commandBufferCount = 1,
                                   .signal = {.fence = fence, .value = fenceValue},
                                   .waitsForSwapchainImage = true,
                                   .presentsSwapchainImage = true});
        if (ok)
        {
            const rasm::SwapchainStatus presented = context.present();
            ok = presented == rasm::SwapchainStatus::OK || presented == rasm::SwapchainStatus::SUBOPTIMAL;
        }

        const double frameMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        const double threadMs = static_cast<double>(rasm::getThreadCpuTicks() - startTicks) / ticksPerMs;
        if (stats != nullptr && frame >= stats->warmup && timed)
        {
            stats->gpuFrameMs.push_back(gpuMs);
            stats->cpuWorkMs.push_back(static_cast<float>(frameMs - context.takeCpuWaitMs()));
            stats->cpuThreadMs.push_back(static_cast<float>(threadMs));
        }
    }
    if (!ok)
    {
        std::printf("A frame of the backend test failed.\n");
        return endBackendTest(context, false);
    }

    ok = context.waitForFence(fence, fenceValue);
    image = {.width = run.width, .height = run.height, .format = rasm::ReadbackFormat::RGBA8_SRGB};
    image.pixels.resize(bytes);
    ok = ok && context.readBuffer(readback, image.pixels.data(), bytes);
    toRgba(format, image.pixels);
    return endBackendTest(context, ok);
}
