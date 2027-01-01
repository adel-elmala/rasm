// clang-format off
#pragma once

#include "rasm/rasm.h"

#include "webPage.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

// The flags that control a run of any example, which verify-change passes to all of them. An example's own feature
// flags (--aa, --bench, ...) stay in its main.cpp.
//   --fixed-step       an example that animates by the clock advances a fixed 1/60 s per frame instead, and so does the
//                      renderer's step for the cameras, the UI and the stats (RendererConfig::fixedDeltaTime)
//   --wait-for-loads   Renderer::waitForLoads before the first frame, so frame N shows the same scene on every run (C16)
//   --headless         no window and no input (PlatformType::HEADLESS, or a Renderer without a nativeWindow): render
//                      --frames frames, write the last to --out, exit
//   --frames N         frames a headless run renders (60)
//   --out <file.png>   where a headless run writes its last frame (frame.png in the working directory)
//   --no-cache         no disk caches (EngineConfig::cacheDir = ""): every shader is compiled and every pipeline built
//   --no-lods          EngineConfig::meshLods off: a mesh is always drawn whole, so a page's frame equals a native one's
//                      (a processor in a page rounds differently when it simplifies a mesh)
//   --transfer-queue on|off   EngineConfig::transferQueue: loads copy on the GPU's copy queue, or on the graphics queue
//   --cooked <dir>     EngineConfig::cookedRoot: the example's models and textures load from the package rasm-cook
//                      made in <dir> (for instance build/<preset>/examples/cooked, which 34_cooked_assets' build makes)
//   --shader-pack <file>  EngineConfig::shaderPack: shaders come from the pack rasm-cook shaders made (for instance
//                      build/<preset>/examples/cooked/shaders.{target}.rpak: {target} is the backend's spirv, dxil,
//                      wgsl or msl), not from the compiler
//   --shader-pack-only EngineConfig::shaderPackOnly: with --shader-pack, every shader comes from the pack, found by its
//                      name, entry point and defines; the shader folder is not read
//   --stats <file.json>  frame times for tools/perf_compare.py: no validation, no UI or stats overlay, 1920 x 1080; with
//                      --headless, every frame after --stats-warmup N (200) adds its FrameStats::gpuFrameMs, frameMs, cpuWorkMs and
//                      cpuThreadMs, and exampleExit writes them to <file.json>
//   --stats-timers     with --stats, also every GPU timer's time per measured frame (FrameStats::gpuTimers, by name; a
//                      name timed several times in a frame, once per view, adds up), for tools/perf_compare.py --timers
//   --record-shaders <file>  EngineConfig::shaderRecord: the shaders compiled from source (the example's own, made in
//                      code) are added to <file>, for rasm-cook shaders --record
//   --backend vulkan|d3d12|metal|webgpu  EngineConfig::preferredBackend (each runs every example; a backend this RASM
//                      was built without, RASM_VULKAN, RASM_D3D12, RASM_METAL or RASM_WEBGPU off, stops the run with
//                      one error)
//   --ao on|off        EngineConfig::ambientOcclusion, for the examples that draw with render(...)
//   --environment-shadows on|off  EngineConfig::environmentShadows, the same way
//   --present-mode fifo|mailbox|immediate  EngineConfig::presentMode: vsync, or its two ways off
// main returns exampleExit(args): a headless run that did not write its frame fails.
#if !defined(RASM_EXAMPLE_BACKEND)
#define RASM_EXAMPLE_BACKEND -1 // cmake/RasmExample.cmake: a build without Vulkan and a macOS package start on another
#endif
struct ExampleArgs
{
    bool                    fixedStep       = false;
    bool                    waitForLoads    = false;
    bool                    headless        = false;
    bool                    noCache         = false;
    bool                    noLods          = false;
    int                     transferQueue   = -1;       // 1 on, 0 off, -1 the example's own setting
    int                     ambientOcclusion = -1;      // 1 on, 0 off, -1 the example's own setting
    int                     environmentShadows = -1;    // 1 on, 0 off, -1 the example's own setting
    const char*             cooked          = nullptr;
    const char*             shaderPack      = nullptr;
    bool                    shaderPackOnly  = false;
    const char*             shaderRecord    = nullptr;
    int                     backend         = RASM_EXAMPLE_BACKEND; // a rasm::Backend, -1 the example's own
    int                     presentMode     = -1;       // a rasm::PresentMode, -1 the example's own
    const char*             stats           = nullptr;
    uint32_t                statsWarmup     = 200;
    bool                    statsTimers     = false;
    std::vector<float>      gpuFrameMs;                 // --stats: one per frame past the warm-up
    std::vector<float>      frameMs;
    std::vector<float>      cpuWorkMs;
    std::vector<float>      cpuThreadMs;
    std::vector<std::pair<std::string, std::vector<float>>> timers; // --stats-timers: each GPU timer's name and times, in the frame's order
    uint32_t                frames          = 60;
    const char*             out             = "frame.png";
    uint32_t                frame           = 0;        // frames exampleRunning let start
    rasm::ReadbackHandle    readback;                   // the copy of the last frame
    bool                    written         = false;    // the last frame is in --out
    const char*             pageHint        = "";       // in a web page: the line under the canvas once it draws (webPage.h)
};

inline ExampleArgs parseExampleArgs(int argc, char** argv)
{
    ExampleArgs args;
    for (int i = 1; i < argc; ++i)
    {
        args.fixedStep      = args.fixedStep    || std::strcmp(argv[i], "--fixed-step") == 0;
        args.waitForLoads   = args.waitForLoads || std::strcmp(argv[i], "--wait-for-loads") == 0;
        args.headless       = args.headless     || std::strcmp(argv[i], "--headless") == 0;
        args.noCache        = args.noCache      || std::strcmp(argv[i], "--no-cache") == 0;
        args.noLods         = args.noLods       || std::strcmp(argv[i], "--no-lods") == 0;
        args.shaderPackOnly = args.shaderPackOnly || std::strcmp(argv[i], "--shader-pack-only") == 0;
        args.statsTimers    = args.statsTimers  || std::strcmp(argv[i], "--stats-timers") == 0;
        if (i + 1 < argc && std::strcmp(argv[i], "--frames") == 0)
            args.frames     = static_cast<uint32_t>(std::max(1, std::atoi(argv[++i])));
        else if (i + 1 < argc && std::strcmp(argv[i], "--out") == 0)
            args.out        = argv[++i];
        else if (i + 1 < argc && std::strcmp(argv[i], "--transfer-queue") == 0)
            args.transferQueue = std::strcmp(argv[++i], "on") == 0 ? 1 : 0;
        else if (i + 1 < argc && std::strcmp(argv[i], "--ao") == 0)
            args.ambientOcclusion = std::strcmp(argv[++i], "on") == 0 ? 1 : 0;
        else if (i + 1 < argc && std::strcmp(argv[i], "--environment-shadows") == 0)
            args.environmentShadows = std::strcmp(argv[++i], "on") == 0 ? 1 : 0;
        else if (i + 1 < argc && std::strcmp(argv[i], "--cooked") == 0)
            args.cooked     = argv[++i];
        else if (i + 1 < argc && std::strcmp(argv[i], "--shader-pack") == 0)
            args.shaderPack = argv[++i];
        else if (i + 1 < argc && std::strcmp(argv[i], "--record-shaders") == 0)
            args.shaderRecord = argv[++i];
        else if (i + 1 < argc && std::strcmp(argv[i], "--stats") == 0)
            args.stats      = argv[++i];
        else if (i + 1 < argc && std::strcmp(argv[i], "--stats-warmup") == 0)
            args.statsWarmup = static_cast<uint32_t>(std::max(0, std::atoi(argv[++i])));
        else if (i + 1 < argc && std::strcmp(argv[i], "--backend") == 0)
        {
            const char* name = argv[++i];
            const char* names[] = {"vulkan", "d3d12", "metal", "webgpu"}; // rasm::Backend's order
            args.backend = -1;
            for (int b = 0; b < 4; ++b)
                args.backend = std::strcmp(name, names[b]) == 0 ? b : args.backend;
            if (args.backend < 0)
            {
                std::fprintf(stderr, "--backend %s: the backends are vulkan, d3d12, metal and webgpu.\n", name);
                std::exit(1);
            }
        }
        else if (i + 1 < argc && std::strcmp(argv[i], "--present-mode") == 0)
        {
            const char* name = argv[++i];
            const char* names[] = {"fifo", "mailbox", "immediate"}; // rasm::PresentMode's order
            args.presentMode = -1;
            for (int m = 0; m < 3; ++m)
                args.presentMode = std::strcmp(name, names[m]) == 0 ? m : args.presentMode;
            if (args.presentMode < 0)
            {
                std::fprintf(stderr, "--present-mode %s: the modes are fifo, mailbox and immediate.\n", name);
                std::exit(1);
            }
        }
    }
    return args;
}

// An Engine's config. A Renderer is headless when its config names no window, which the example decides.
inline void applyExampleArgs(const ExampleArgs& args, rasm::EngineConfig& config)
{
    if (args.headless)
        config.platform         = rasm::PlatformType::HEADLESS;
#if defined(__EMSCRIPTEN__)
    applyPage(config, args.headless);
#endif
    if (args.fixedStep)
        config.fixedDeltaTime   = 1.0f / 60.0f;
    if (args.noCache)
        config.cacheDir         = "";
    if (args.noLods)
        config.meshLods         = false;
    if (args.ambientOcclusion >= 0)
        config.ambientOcclusion = args.ambientOcclusion == 1;
    if (args.environmentShadows >= 0)
        config.environmentShadows = args.environmentShadows == 1;
    if (args.transferQueue >= 0)
        config.transferQueue    = args.transferQueue == 1;
    if (args.cooked != nullptr)
        config.cookedRoot       = args.cooked;
    if (args.shaderPack != nullptr)
        config.shaderPack       = args.shaderPack;
    if (args.shaderPackOnly)
        config.shaderPackOnly   = true;
    if (args.shaderRecord != nullptr)
        config.shaderRecord     = args.shaderRecord;
    if (args.backend >= 0)
        config.preferredBackend = static_cast<rasm::Backend>(args.backend);
    if (args.presentMode >= 0)
        config.presentMode      = static_cast<rasm::PresentMode>(args.presentMode);
    if (args.stats != nullptr && args.headless)
    {
        config.enableValidation = false;
        config.ui               = false;
        config.showStats        = false;
        config.windowWidth      = 1920;
        config.windowHeight     = 1080;
    }
}

inline void applyExampleArgs(const ExampleArgs& args, rasm::RendererConfig& config)
{
    if (args.fixedStep)
        config.fixedDeltaTime   = 1.0f / 60.0f;
    if (args.noCache)
        config.cacheDir         = "";
    if (args.noLods)
        config.meshLods         = false;
    if (args.ambientOcclusion >= 0)
        config.ambientOcclusion = args.ambientOcclusion == 1;
    if (args.environmentShadows >= 0)
        config.environmentShadows = args.environmentShadows == 1;
    if (args.transferQueue >= 0)
        config.transferQueue    = args.transferQueue == 1;
    if (args.shaderPack != nullptr)
        config.shaderPack       = args.shaderPack;
    if (args.shaderPackOnly)
        config.shaderPackOnly   = true;
    if (args.shaderRecord != nullptr)
        config.shaderRecord     = args.shaderRecord;
    if (args.backend >= 0)
        config.preferredBackend = static_cast<rasm::Backend>(args.backend);
    if (args.presentMode >= 0)
        config.presentMode      = static_cast<rasm::PresentMode>(args.presentMode);
    if (args.stats != nullptr && args.headless)
    {
        config.enableValidation = false;
        config.ui               = false;
        config.showStats        = false;
        config.windowWidth      = 1920;
        config.windowHeight     = 1080;
    }
}

// The frame loop's condition, in place of Renderer::running, for an Engine or a Renderer. Headless, it asks for a copy
// of the last frame before that frame starts (readFrame copies the next frame), and once it is rendered writes it to
// --out and ends the loop.
inline bool exampleRunning(rasm::Renderer& engine, ExampleArgs& args)
{
    if (!engine.running())
        return false;
    // getFrameStats from the first frame on, so every frame is measured; its stats are those of a frame that ended.
    if (args.stats != nullptr && args.headless)
    {
        const rasm::FrameStats& stats = engine.getFrameStats();
        // Frame 0 and the frames before the first readback have no times yet. WebGPU on a Mac and in a page has no GPU
        // timers (D82), so there the list of GPU times stays empty.
#if defined(__APPLE__) || defined(__EMSCRIPTEN__)
        const bool hasGpuTimers = args.backend != static_cast<int>(rasm::Backend::WEBGPU);
#else
        const bool hasGpuTimers = true;
#endif
        if (args.frame >= args.statsWarmup && (stats.gpuFrameMs > 0.0f || !hasGpuTimers))
        {
            if (hasGpuTimers)
                args.gpuFrameMs.push_back(stats.gpuFrameMs);
            args.frameMs.push_back(stats.frameMs);
            args.cpuWorkMs.push_back(stats.cpuWorkMs);
            args.cpuThreadMs.push_back(stats.cpuThreadMs);
            for (uint32_t i = 0; args.statsTimers && i < stats.gpuTimerCount; ++i)
            {
                const rasm::GpuTimer& timer = stats.gpuTimers[i];
                auto found = std::find_if(args.timers.begin(), args.timers.end(), [&](const std::pair<std::string, std::vector<float>>& entry) { return entry.first == timer.name; });
                if (found == args.timers.end())
                    found = args.timers.insert(args.timers.end(), {timer.name, {}});
                // Seen before in this frame (another view's): its times add up.
                if (found->second.size() == args.frameMs.size())
                    found->second.back() += timer.milliseconds;
                else
                    found->second.push_back(timer.milliseconds);
            }
        }
    }
    if (!args.headless)
    {
#if defined(__EMSCRIPTEN__)
        updatePage(engine, args.frame++, args.pageHint);
#endif
        return true;
    }
    if (args.frame > args.frames)
        return false;
    if (args.frame == args.frames)
    {
        ++args.frame;
        rasm::ReadbackImage image;
        args.written        = engine.takeReadback(args.readback, image) && rasm::writePng(args.out, image);
        if (args.written)
            std::printf("Wrote frame %u to %s.\n", args.frames, args.out);
        return false;
    }
    if (++args.frame == args.frames)
        args.readback       = engine.readFrame();
    return true;
}

// After pollEvents: the user pressed a mouse button or turned the wheel this frame, outside the UI. An example with a
// scripted camera hands it over then.
inline bool cameraTaken(rasm::Renderer& engine)
{
    uint32_t count = 0;
    const rasm::InputEvent* events = engine.getInputEvents(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        if ((events[i].type == rasm::InputEventType::MOUSE_BUTTON && events[i].down) || events[i].type == rasm::InputEventType::MOUSE_WHEEL)
            return !engine.getUiInputCapture().mouse;
    }
    return false;
}

// --stats' file: JSON with one list per time, a value per measured frame. A name (a timer's, which an application's
// pass names) has its quotes and backslashes escaped.
inline void writeStatsList(std::ofstream& file, const char* name, const std::vector<float>& values, const char* end)
{
    file << "  \"";
    for (const char* c = name; *c != '\0'; ++c)
        file << (*c == '"' || *c == '\\' ? "\\" : "") << *c;
    file << "\": [";
    for (size_t i = 0; i < values.size(); ++i)
        file << (i == 0 ? "" : ", ") << values[i];
    file << "]" << end << "\n";
}

inline bool writeStats(const ExampleArgs& args)
{
    std::ofstream file(args.stats);
    file << "{\n  \"warmup\": " << args.statsWarmup << ",\n  \"frames\": " << args.frames << ",\n";
    writeStatsList(file, "gpuFrameMs", args.gpuFrameMs, ",");
    writeStatsList(file, "frameMs", args.frameMs, ",");
    writeStatsList(file, "cpuWorkMs", args.cpuWorkMs, ",");
    writeStatsList(file, "cpuThreadMs", args.cpuThreadMs, args.timers.empty() ? "" : ",");
    if (!args.timers.empty())
    {
        file << "  \"timers\": {\n";
        for (auto it = args.timers.begin(); it != args.timers.end(); ++it)
        {
            file << "  ";
            writeStatsList(file, it->first.c_str(), it->second, std::next(it) == args.timers.end() ? "" : ",");
        }
        file << "  }\n";
    }
    file << "}\n";
    file.close();
    return !file.fail();
}

// The exit status: 1 for a headless run whose frame is not in --out (the copy or the write failed, or the loop ended
// before frame N), or whose --stats were not measured or could not be written.
inline int exampleExit(const ExampleArgs& args)
{
    if (args.stats != nullptr && !args.headless)
    {
        std::fprintf(stderr, "error: --stats needs --headless; nothing was measured.\n");
        return 1;
    }
    if (args.stats != nullptr && args.frameMs.empty())
    {
        std::fprintf(stderr, "error: no frame was measured for --stats (--frames must be more than --stats-warmup).\n");
        return 1;
    }
    if (args.stats != nullptr && !writeStats(args))
    {
        std::fprintf(stderr, "error: the frame stats could not be written to %s.\n", args.stats);
        return 1;
    }
    if (!args.headless || args.written)
        return 0;
    std::fprintf(stderr, "error: frame %u was not written to %s.\n", args.frames, args.out);
    return 1;
}
// clang-format on
