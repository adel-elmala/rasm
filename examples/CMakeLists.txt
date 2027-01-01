include(RasmExample)

# The web preset's examples are pages: 21_renderer.html, the renderer alone, and four with an Engine, which the docs
# site shows live: a map, a point cloud, a model and the scenes that run inside the guides. Each fetches the WGSL shader pack beside it (page.html) and its
# files (webPage.h). The program waits for the GPU and for the next frame, so the browser must be able to suspend it:
# JSPI, or ASYNCIFY for a browser without it, which makes the program larger.
if (EMSCRIPTEN)
    set(RASM_WEB_SUSPEND JSPI CACHE STRING "How a page's program waits: JSPI or ASYNCIFY")
    set(pages 21_renderer 24_map_tiles 28_point_cloud 40_web_model 43_guide_labs)
    rasm_add_example(21_renderer rasm::renderer)
    rasm_add_example(24_map_tiles)
    rasm_add_example(28_point_cloud)
    rasm_add_example(40_web_model)
    rasm_add_example(43_guide_labs)
    # What a page's program is linked with, here and in apps/viewer. EXIT_RUNTIME tells the page when main returned, which it only does when something failed. Asyncify saves the
    # suspended calls in a stack of its own, 4 KB by default.
    set(options -s${RASM_WEB_SUSPEND}=1 -sEXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=1MB
                -sEXPORTED_RUNTIME_METHODS=FS,addRunDependency,removeRunDependency --shell-file "${CMAKE_CURRENT_SOURCE_DIR}/page.html")
    if (RASM_WEB_SUSPEND STREQUAL "ASYNCIFY")
        list(APPEND options -sASYNCIFY_STACK_SIZE=65536)
    endif()
    foreach (page IN LISTS pages)
        set_target_properties(${page} PROPERTIES SUFFIX ".html" LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/page.html")
        target_link_options(${page} PRIVATE ${options})
    endforeach()
    set(rasm_page_options ${options} PARENT_SCOPE)
    return()
endif()

rasm_add_example(00_hello_scene)
rasm_add_example(01_render_graph)
rasm_add_example(02_gltf)
rasm_add_example(03_instances)
rasm_add_example(04_compute)
rasm_add_example(05_city)
rasm_add_example(06_shadows)
rasm_add_example(07_lights)
rasm_add_example(08_ibl)
rasm_add_example(09_gltf_materials)
rasm_add_example(10_ktx2_textures)
rasm_add_example(11_many_lights)
rasm_add_example(12_animation)
rasm_add_example(13_skinning)
rasm_add_example(14_morph_targets)
rasm_add_example(16_headless)
rasm_add_example(17_streaming)
rasm_add_example(18_meshlets)
rasm_add_example(20_views)
rasm_add_example(23_large_world)
rasm_add_example(24_map_tiles)
rasm_add_example(25_vector_map)
rasm_add_example(26_picking)
rasm_add_example(27_cad_views)
rasm_add_example(28_point_cloud)
rasm_add_example(29_point_streaming)
rasm_add_example(30_glyphs)
rasm_add_example(31_oit)
rasm_add_example(32_export)
rasm_add_example(35_scene_file)
rasm_add_example(36_animation_player)
rasm_add_example(37_attachments)
rasm_add_example(38_particles)
rasm_add_example(39_decals)
rasm_add_example(40_web_model)
rasm_add_example(41_sky)
# A game in parts: the rules and the level, which tests/foxGameTests.cpp also plays, its camera and its look.
rasm_add_example(42_fox_game)
target_sources(42_fox_game PRIVATE 42_fox_game/effects.cpp 42_fox_game/followCamera.cpp 42_fox_game/game.cpp 42_fox_game/gameSounds.cpp 42_fox_game/level.cpp 42_fox_game/miniaudioImpl.cpp 42_fox_game/scenery.cpp 42_fox_game/shades.cpp 42_fox_game/synth.cpp)
# miniaudio mixes and plays the game's sounds. It is this example's own: RASM has no sound. It loads the system's audio
# library at run time, so there is nothing to link but the threads and the math it calls on Linux. MA_NO_NULL: without a device the
# game says so, in place of a pretended one that takes the sound.
find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)
find_package(Threads REQUIRED)
target_include_directories(42_fox_game SYSTEM PRIVATE ${MINIAUDIO_INCLUDE_DIR})
target_compile_definitions(42_fox_game PRIVATE MA_NO_DECODING MA_NO_GENERATION MA_NO_NULL)
target_link_libraries(42_fox_game PRIVATE Threads::Threads ${CMAKE_DL_LIBS} $<$<PLATFORM_ID:Linux>:m>)
rasm_add_example(43_guide_labs)
# Loads a package its build cooks with rasm-cook (rasm_cook_assets): build/<preset>/examples/cooked, which any example
# also loads with --cooked <dir>. QUALITY fast keeps the cook short; a game ships with the default quality.
if (TARGET rasm::cook)
    rasm_add_example(34_cooked_assets)
    rasm_cook_assets(34_cooked_assets_package
                     SOURCE_ROOT "${PROJECT_SOURCE_DIR}/assets"
                     OUTPUT_DIR cooked
                     QUALITY fast
                     MODELS models/gltf/DamagedHelmet/DamagedHelmet.gltf models/gltf/FlightHelmet/FlightHelmet.gltf models/gltf/Fox/Fox.glb
                            models/gltf/AnimatedMorphCube/AnimatedMorphCube.glb models/obj/rubber_duck/rubber_duck.obj
                     COLOR_TEXTURES models/obj/rubber_duck/rubber_duck.jpg
                     ENVIRONMENTS environments/venice_sunset_2k.hdr)
    add_dependencies(34_cooked_assets 34_cooked_assets_package)
    set(cooked "${CMAKE_CURRENT_BINARY_DIR}/cooked")
    if (RASM_EXAMPLE_PORTABLE)
        set(cooked "cooked")
    endif()
    target_compile_definitions(34_cooked_assets PRIVATE RASM_EXAMPLE_COOKED_DIR="${cooked}")
    # The shader packs, cooked by a rasm-cook with Slang, one per backend of this build: cooked/shaders.spirv.rpak, .dxil
    # and .wgsl. The example names them shaders.{target}.rpak, so the renderer reads the one of the backend that runs.
    # Without its pack (RASM_EXAMPLE_DXIL_PACK or RASM_EXAMPLE_WGSL_PACK off) D3D12 or WebGPU logs an error and compiles.
    # Metal has none: 300 MB. DXC gets faster with processes, so the DXIL pack takes one per hardware thread. Any example
    # also loads a pack with --shader-pack <file>, which a RASM built without Slang needs.
    if (RASM_SLANG)
        set(packs)
        if (RASM_VULKAN)
            list(APPEND packs spirv)
        endif()
        if (RASM_D3D12 AND RASM_EXAMPLE_DXIL_PACK)
            list(APPEND packs dxil)
        endif()
        if (RASM_WEBGPU AND RASM_EXAMPLE_WGSL_PACK)
            list(APPEND packs wgsl)
        endif()
        foreach (target IN LISTS packs)
            set(jobs 1)
            if (target STREQUAL dxil)
                cmake_host_system_information(RESULT jobs QUERY NUMBER_OF_LOGICAL_CORES)
            endif()
            rasm_cook_shaders(34_cooked_assets_shaders_${target} SHADER_DIR "${PROJECT_SOURCE_DIR}/shaders" OUTPUT cooked/shaders.${target}.rpak TARGET ${target} JOBS ${jobs})
            add_dependencies(34_cooked_assets 34_cooked_assets_shaders_${target})
        endforeach()
        set(pack "${cooked}/shaders.{target}.rpak")
        target_compile_definitions(34_cooked_assets PRIVATE RASM_EXAMPLE_SHADER_PACK="${pack}")
    endif()
endif()
# The renderer alone: no window, no SDL, no loaders. It links rasm::renderer only, so the build checks that the renderer
# needs neither the SDL platform nor the file loaders.
rasm_add_example(21_renderer rasm::renderer)
# A C program: compiled as C99, it reaches RASM only through rasm_c.h and the rasm_c shared library.
if (RASM_C_API)
    rasm_add_example(22_c_api rasm::c)
    set_target_properties(22_c_api PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if (UNIX AND NOT APPLE)
        target_link_libraries(22_c_api PRIVATE m)
    endif()
    # Its own frame from C: RASM's passes and three of its own, through the render graph.
    rasm_add_example(33_c_render_graph rasm::c)
    set_target_properties(33_c_render_graph PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    # A Dear ImGui window drawn from C through cimgui, a copy of Dear ImGui of its own that shares RASM's context.
    if (RASM_C_IMGUI_EXAMPLE)
        include(RasmCimgui)
        target_link_libraries(33_c_render_graph PRIVATE rasm_cimgui)
        target_compile_definitions(33_c_render_graph PRIVATE RASM_C_IMGUI_EXAMPLE)
    endif()
    if (UNIX AND NOT APPLE)
        target_link_libraries(33_c_render_graph PRIVATE m)
    endif()
endif()
# Calls ImGui itself, so it needs a rasm with Dear ImGui.
if (RASM_IMGUI)
    rasm_add_example(15_debug_ui)
endif()
# Opens its own SDL3 window and hands RASM the native handle, as an application with its own event loop does.
find_package(SDL3 CONFIG REQUIRED)
rasm_add_example(19_embedding)
target_link_libraries(19_embedding PRIVATE SDL3::SDL3)
