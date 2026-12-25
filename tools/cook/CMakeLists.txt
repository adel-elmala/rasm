include(RasmRuntimeDlls)

# rasm-cook: the offline step that turns models and textures into a package (.rmesh, .ktx2, rasm-cook.json) that the
# AssetLoader reads without importing anything. rasm_cook is its code as a library, which rasm_tests links too. It uses
# RASM's private importer (src/), so it is built with RASM, and it is the only target that encodes textures.
find_package(Ktx CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(meshoptimizer CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(Stb REQUIRED)
find_path(TINYGLTF_INCLUDE_DIRS "tiny_gltf.h" REQUIRED)

add_library(rasm_cook STATIC "cook.cpp" "cookShaders.cpp")
target_link_libraries(rasm_cook PUBLIC rasm::rasm PRIVATE KTX::ktx nlohmann_json::nlohmann_json meshoptimizer::meshoptimizer spdlog::spdlog)
target_include_directories(rasm_cook PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src")
target_include_directories(rasm_cook SYSTEM PRIVATE ${Stb_INCLUDE_DIR} ${TINYGLTF_INCLUDE_DIRS})
target_compile_definitions(rasm_cook PRIVATE GLM_FORCE_EXPLICIT_CTOR)
# rasm-cook shaders --check --target wgsl checks the WGSL with Dawn's Tint, through a headless WebGPU device.
if (RASM_WEBGPU)
    target_compile_definitions(rasm_cook PRIVATE RASM_WEBGPU=1)
endif()
if (RASM_METAL)
    target_compile_definitions(rasm_cook PRIVATE RASM_METAL=1)
endif()

add_executable(rasm-cook "main.cpp")
add_executable(rasm::cook ALIAS rasm-cook)
set_target_properties(rasm-cook PROPERTIES EXPORT_NAME cook)
target_link_libraries(rasm-cook PRIVATE rasm_cook spdlog::spdlog)
rasm_copy_runtime_dlls(rasm-cook)
