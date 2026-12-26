# The viewer (README.md): an application like any other, on rasm::rasm and its public headers alone. It takes the
# examples' run flags (examples/exampleArgs.h), so a script can run it without a window.
include(RasmRuntimeDlls)

# HTTP, for a scan at a web address: the system's on macOS and Linux (libcurl4-openssl-dev), vcpkg's on Windows.
find_package(CURL 7.87 REQUIRED)

add_executable(rasm_viewer main.cpp scan.cpp scanView.cpp sortedFiles.cpp httpFile.cpp)
target_link_libraries(rasm_viewer PRIVATE rasm::rasm CURL::libcurl)
target_include_directories(rasm_viewer PRIVATE "${PROJECT_SOURCE_DIR}/examples")
target_compile_definitions(rasm_viewer PRIVATE RASM_EXAMPLE_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders")
# The rasm::Backend it starts on: Metal on a Mac, which every Mac it runs on has, and Vulkan elsewhere.
if (RASM_METAL)
    target_compile_definitions(rasm_viewer PRIVATE RASM_EXAMPLE_BACKEND=2)
elseif (NOT RASM_VULKAN)
    target_compile_definitions(rasm_viewer PRIVATE RASM_EXAMPLE_BACKEND=$<IF:$<BOOL:${RASM_D3D12}>,1,3>)
endif()
rasm_copy_runtime_dlls(rasm_viewer)
