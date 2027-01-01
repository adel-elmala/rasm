include(RasmRuntimeDlls)

find_package(doctest CONFIG REQUIRED)
# doctest includes <ciso646>, which is not in C++20: libstdc++'s has a #warning, shown although doctest is a system header.
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_compile_options("-Wno-#warnings")
endif()
find_package(glm CONFIG REQUIRED)
find_package(Ktx CONFIG REQUIRED)

add_executable(rasm_tests
            "main.cpp"
            "animationTests.cpp"
            "animationPlaybackTests.cpp"
            "animationPoseTests.cpp"
            "blendSortTests.cpp"
            "particleRulesTests.cpp"
            "decalTests.cpp"
            "exportTests.cpp"
            "cApiHandleTests.cpp"
            "autoExposureTests.cpp"
            "bloomTests.cpp"
            "cacheFileTests.cpp"
            "cameraTests.cpp"
            "environmentShadowTests.cpp"
            "environmentTests.cpp"
            "gltfImportTests.cpp"
            "gpuPtrTests.cpp"
            "gpuTableTests.cpp"
            "handleTests.cpp"
            "importMeshText.cpp"
            "inputTests.cpp"
            "inspectorTests.cpp"
            "labelPlacementTests.cpp"
            "ktxImageTests.cpp"
            "lightClustersTests.cpp"
            "localShadowsTests.cpp"
            "memoryAliasingTests.cpp"
            "meshLodTests.cpp"
            "meshletTests.cpp"
            "meshTests.cpp"
            "morphTargetsTests.cpp"
            "pageBufferTests.cpp"
            "pathTests.cpp"
            "pickingTests.cpp"
            "clipPlaneTests.cpp"
            "gridTests.cpp"
            "presentModeTests.cpp"
            "rangeAllocatorTests.cpp"
            "threadClockTests.cpp"
            "readbackTests.cpp"
            "releaseQueueTests.cpp"
            "rendererConfigTests.cpp"
            "renderSpaceTests.cpp"
            "renderGraphTests.cpp"
            "resourceDescTests.cpp"
            "shaderPackTests.cpp"
            "shadowCascadesTests.cpp"
            "skinningTests.cpp"
            "fogTests.cpp"
            "skyTests.cpp"
            "taaTests.cpp"
            "textureStatesTests.cpp"
            "textureUploadTests.cpp"
            "terrainTests.cpp"
            "textTests.cpp"
            "vectorTests.cpp"
            "pointCloudTests.cpp"
            "pointCloudOctreeTests.cpp"
            "pointCloudLoadTests.cpp"
            "copcFileTests.cpp"
            "geoKeysTests.cpp"
            "copcWriterTests.cpp"
            "glyphsTests.cpp"
            "tileResidencyTests.cpp"
            "transformTests.cpp"
            "uiTests.cpp"
            "uploadManagerTests.cpp"
            "viewTests.cpp"
            "weightedBlendTests.cpp"
            "wgslPruneTests.cpp"
            "workerPoolTests.cpp"
            "cookedMeshTests.cpp"
            "cookTests.cpp"
            "sceneFileTests.cpp"
    )

if (RASM_VULKAN)
    target_sources(rasm_tests PRIVATE "vulkanUtilsTests.cpp")
endif()
# The rules of the game in examples/42_fox_game.
target_sources(rasm_tests PRIVATE "foxGameTests.cpp" "${PROJECT_SOURCE_DIR}/examples/42_fox_game/followCamera.cpp" "${PROJECT_SOURCE_DIR}/examples/42_fox_game/game.cpp" "${PROJECT_SOURCE_DIR}/examples/42_fox_game/level.cpp" "${PROJECT_SOURCE_DIR}/examples/42_fox_game/shades.cpp" "${PROJECT_SOURCE_DIR}/examples/42_fox_game/synth.cpp")
target_include_directories(rasm_tests PRIVATE "${PROJECT_SOURCE_DIR}/examples/42_fox_game")
# The viewer's coordinate systems, map tiles and ground, without its web reader.
target_sources(rasm_tests PRIVATE "viewer/coordinateSystemTests.cpp" "viewer/cutTests.cpp" "viewer/mapGroundTests.cpp" "viewer/mapHeightsTests.cpp" "viewer/mapTilesTests.cpp" "viewer/measureTests.cpp" "viewer/pointCounterTests.cpp" "viewer/scanColorsTests.cpp" "viewer/shareLinkTests.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/coordinateSystem.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/cut.cpp"
                                  "${PROJECT_SOURCE_DIR}/apps/viewer/mapGround.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/mapHeights.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/mapTiles.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/measure.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/pointCounter.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/scanColors.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/shareLink.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/webAddress.cpp")
target_include_directories(rasm_tests PRIVATE "${PROJECT_SOURCE_DIR}/apps")
# The shader cache tests compile with Slang.
if (RASM_SLANG)
    target_sources(rasm_tests PRIVATE "shaderCacheTests.cpp")
endif()

# The KTX tests encode small Basis images in memory with libktx, and the point cloud load tests write LAZ files with
# LASzip, so they need no test files.
find_package(laszip REQUIRED)
# The export tests read the PNG and EXR files the image writer deflates.
find_package(ZLIB REQUIRED)
target_link_libraries(rasm_tests PRIVATE rasm::rasm rasm_cook doctest::doctest KTX::ktx laszip::laszip ZLIB::ZLIB)
# Private classes such as rhi::UploadManager are tested against a fake rhi::Device.
target_include_directories(rasm_tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(rasm_tests PRIVATE RASM_TEST_EXECUTABLE_DIR="$<TARGET_FILE_DIR:rasm_tests>"
                                              RASM_TEST_DEFAULT_SHADER_DIR="${RASM_SHADER_DIR}"
                                              RASM_TEST_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
                                              RASM_TEST_FONT="${PROJECT_SOURCE_DIR}/assets/fonts/Roboto-Medium.ttf")
rasm_copy_runtime_dlls(rasm_tests)

add_test(NAME rasm_tests COMMAND rasm_tests)

# The viewer's web reader and its map's images, against a web server of the test's own.
if (RASM_BUILD_VIEWER AND RASM_IMGUI)
    find_package(CURL 7.87 REQUIRED)
    find_package(Python3 COMPONENTS Interpreter)
    add_executable(rasm_viewer_http_tests "main.cpp" "viewer/httpFileTests.cpp" "viewer/mapImagesTests.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/cacheFolder.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/httpFile.cpp"
                                          "${PROJECT_SOURCE_DIR}/apps/viewer/mapImages.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/mapTiles.cpp" "${PROJECT_SOURCE_DIR}/apps/viewer/webAddress.cpp")
    target_link_libraries(rasm_viewer_http_tests PRIVATE CURL::libcurl doctest::doctest glm::glm)
    target_include_directories(rasm_viewer_http_tests PRIVATE "${PROJECT_SOURCE_DIR}/apps/viewer")
    target_compile_definitions(rasm_viewer_http_tests PRIVATE _CRT_SECURE_NO_WARNINGS) # std::getenv on Windows
    rasm_copy_runtime_dlls(rasm_viewer_http_tests)
    if (Python3_FOUND)
        add_test(NAME rasm_viewer_http_tests COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/viewer/http_test.py" $<TARGET_FILE:rasm_viewer_http_tests>)
    endif()
endif()

# The C API as a binding uses it: rasm_c_tests links only the rasm_c shared library (the C++ headers give the defaults to
# compare with), and the header checks are C programs, built as strict C99 and C11 against rasm_c_renderer.
# rasm_c_tests and the image tests render, so a RASM without Slang (RASM_SLANG off), which draws only from a shader pack,
# builds neither.
if (RASM_C_API AND RASM_SLANG)
    add_executable(rasm_c_tests "main.cpp" "cApiTests.cpp")
    target_link_libraries(rasm_c_tests PRIVATE rasm::c doctest::doctest glm::glm)
    target_include_directories(rasm_c_tests PRIVATE "${PROJECT_SOURCE_DIR}/include")
    target_compile_definitions(rasm_c_tests PRIVATE RASM_TEST_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden/lavapipe"
                                                    RASM_TEST_C_LIBRARY_NAME="$<TARGET_FILE_NAME:rasm_c>"
                                                    RASM_TEST_FONT="${PROJECT_SOURCE_DIR}/assets/fonts/Roboto-Medium.ttf")
    # Dear ImGui's headers only, as a binding has them: the UI calls' sizes to check against rasm_c's.
    if (RASM_IMGUI)
        find_package(imgui CONFIG REQUIRED)
        target_include_directories(rasm_c_tests PRIVATE $<TARGET_PROPERTY:imgui::imgui,INTERFACE_INCLUDE_DIRECTORIES>)
        target_compile_definitions(rasm_c_tests PRIVATE RASM_IMGUI)
    endif()
    rasm_copy_runtime_dlls(rasm_c_tests)
    add_test(NAME rasm_c_tests COMMAND rasm_c_tests)
endif()

if (RASM_C_API)
    foreach (rasm_c_standard 99 11)
        set(rasm_target rasm_c_header_c${rasm_c_standard})
        add_executable(${rasm_target} "cApiHeaderCheck.c")
        target_link_libraries(${rasm_target} PRIVATE rasm::c_renderer)
        set_target_properties(${rasm_target} PROPERTIES C_STANDARD ${rasm_c_standard} C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
        target_compile_options(${rasm_target} PRIVATE -Wall -Wextra -pedantic -Werror)
        rasm_copy_runtime_dlls(${rasm_target})
        add_test(NAME ${rasm_target} COMMAND ${rasm_target})
    endforeach()
endif()

if (NOT RASM_SLANG)
    return()
endif()

# Golden-image tests: render scenes headless and compare them with tests/golden/lavapipe. The goldens are lavapipe's,
# so tools/image_tests.py runs them on that driver; the presets' ctest leaves out the label "image".
add_executable(rasm_image_tests "image/imageTests.cpp" "image/allocationCounter.cpp" "image/backendTests.cpp")
target_link_libraries(rasm_image_tests PRIVATE rasm::rasm)
# The backend tests render with a RenderContext alone and compile their shader with the private ShaderCompiler.
target_include_directories(rasm_image_tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
# On macOS backend_present draws into a CAMetalLayer of its own, in no window.
if (APPLE)
    target_link_libraries(rasm_image_tests PRIVATE "-framework QuartzCore")
endif()
target_compile_definitions(rasm_image_tests PRIVATE RASM_IMAGE_TESTS_ASSET_ROOT="${PROJECT_SOURCE_DIR}/assets"
                                                    RASM_IMAGE_TESTS_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
                                                    RASM_IMAGE_TESTS_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden/lavapipe"
                                                    RASM_IMAGE_TESTS_OUT_DIR="${CMAKE_BINARY_DIR}/image-tests"
                                                    RASM_IMAGE_TESTS_SPONZA="${PROJECT_SOURCE_DIR}/build/test-assets/Sponza/glTF/Sponza.gltf")
rasm_copy_runtime_dlls(rasm_image_tests)
# The cooked_helmet test loads a package rasm-cook makes at build time.
rasm_cook_assets(rasm_image_tests_package SOURCE_ROOT "${PROJECT_SOURCE_DIR}/assets" OUTPUT_DIR "${CMAKE_BINARY_DIR}/image-tests-cooked" QUALITY fast
                 MODELS models/gltf/DamagedHelmet/DamagedHelmet.gltf)
add_dependencies(rasm_image_tests rasm_image_tests_package)
target_compile_definitions(rasm_image_tests PRIVATE RASM_IMAGE_TESTS_COOKED_DIR="${CMAKE_BINARY_DIR}/image-tests-cooked")

# Vulkan is the program's default backend; a build without it tests the first one it has.
set(rasm_image_backend)
if (NOT RASM_VULKAN)
    set(rasm_image_backend --backend $<IF:$<BOOL:${RASM_METAL}>,metal,$<IF:$<BOOL:${RASM_D3D12}>,d3d12,webgpu>>)
endif()
add_test(NAME rasm_image_tests COMMAND rasm_image_tests ${rasm_image_backend})
set_tests_properties(rasm_image_tests PROPERTIES LABELS image)
