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

    constexpr glm::vec4 CLEAR_COLOR(0.2f, 0.4f, 0.8f, 1.0f); // linear
    constexpr glm::vec4 TINT(1.0f, 0.9f, 0.8f, 1.0f);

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

    rasm::ShaderHandle compileShader(rasm::ShaderCompiler &compiler, rasm::RenderContext &context, rasm::ShaderType type, const char *entryPoint)
    {
        const char *suffix = type == rasm::ShaderType::VERTEX ? ".vert" : ".frag";
        auto compiled = compiler.compileFromString(FULLSCREEN_SHADER, std::string("backend_fullscreen") + suffix + ".slang", entryPoint);
        if (compiled.code.empty())
        {
            std::printf("The backend test's shader (%s) did not compile.\n", entryPoint);
            return {};
        }
        return context.createShader({.name = std::string("Backend Test") + suffix, .type = type, .entryPoint = entryPoint, .code = std::move(compiled.code)});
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
                             .cacheDir = ""}))
    {
        std::printf("The render context did not start.\n");
        return false;
    }

    const rasm::Format format = context.getSwapchainImageFormat();
    rasm::PipelineHandle pipeline;
    if (run.scene == BackendScene::FULLSCREEN)
    {
        rasm::ShaderCompiler compiler;
        const auto target = run.backend == rasm::Backend::DX12     ? rasm::ShaderCompiler::Target::DXIL
                            : run.backend == rasm::Backend::WEBGPU ? rasm::ShaderCompiler::Target::WGSL
                            : run.backend == rasm::Backend::METAL  ? rasm::ShaderCompiler::Target::MSL
                                                                   : rasm::ShaderCompiler::Target::SPIRV;
        if (!compiler.initialize(target, run.shaderDir, "", 1))
            return endBackendTest(context, false);
        const rasm::ShaderHandle vertex = compileShader(compiler, context, rasm::ShaderType::VERTEX, "vertMain");
        const rasm::ShaderHandle fragment = compileShader(compiler, context, rasm::ShaderType::FRAGMENT, "fragMain");
        compiler.shutdown();
        if (!vertex.isValid() || !fragment.isValid())
            return endBackendTest(context, false);
        rasm::PipelineDesc desc = {.name = "Backend Test",
                                   .vertexShader = vertex,
                                   .fragmentShader = fragment,
                                   .descriptorSetLayout = context.getBindlessDescriptorSetLayout(),
                                   .blendMode = rasm::BlendMode::PREMULTIPLIED_ALPHA,
                                   .depthWrite = false,
                                   .depthTest = false};
        desc.colorAttachmentFormats[0] = format;
        pipeline = context.createPipeline(desc);
        if (!pipeline.isValid())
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
        ok = ok && context.transitionImageLayout(commandBuffer, target, rasm::TextureUsage::COLOR_ATTACHMENT, true);
        ok = ok && context.beginRendering(commandBuffer, &target, 1, {}, CLEAR_COLOR);
        if (ok && pipeline.isValid())
        {
            context.setViewport(commandBuffer, 0.0f, 0.0f, static_cast<float>(run.width), static_cast<float>(run.height));
            context.setScissor(commandBuffer, 0, 0, run.width, run.height);
            context.setCullMode(commandBuffer, rasm::CullMode::NONE);
            context.bindPipeline(commandBuffer, pipeline);
            context.pushConstants(commandBuffer, pipeline, &TINT, sizeof(TINT));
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
