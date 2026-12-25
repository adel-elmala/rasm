// clang-format off
#pragma once

#include "rasm/rasm.h"

#include <cstdint>
#include <string>
#include <vector>

// The bring-up tests every backend runs before its renderer does (development plan, phase 6): a RenderContext alone, its
// shaders compiled for the backend's target, renders frames into its swapchain and reads the last one back.
enum class BackendScene
{
    NONE,
    CLEAR,          // the swapchain image cleared to a color
    FULLSCREEN,     // cleared, then a full-screen triangle with push constants, blended premultiplied over the clear
    TEXTURE,        // two filled textures sampled through the bindless set: a checker (nearest, repeat), four corners (linear, clamp)
    STORAGE,        // a compute pass writes a storage image, then a full-screen pass reads it back through the bindless set
};

// The frame times of a run with stats (tools/perf_compare.py --backend), one per frame after the warm-up.
struct BackendStats
{
    uint32_t                warmup          = 0;
    std::vector<float>      gpuFrameMs;
    std::vector<float>      cpuWorkMs;
    std::vector<float>      cpuThreadMs;
};

struct BackendRun
{
    rasm::Backend           backend         = rasm::Backend::VULKAN;
    BackendScene            scene           = BackendScene::NONE;
    bool                    window          = false;    // into a hidden window's swapchain (Windows; macOS: a CAMetalLayer in no window), not an offscreen one
    rasm::PresentMode       presentMode     = rasm::PresentMode::FIFO; // the window's
    bool                    validation      = true;
    uint32_t                width           = 0;
    uint32_t                height          = 0;
    uint32_t                frames          = 4;        // the last is read back
    std::string             shaderDir;
};

bool                        backendWindowsWork();
bool                        renderBackendTest(const BackendRun& run, rasm::ReadbackImage& image, BackendStats* stats);
// clang-format on
