# vcpkg's community wasm32-emscripten triplet, for the web preset, always with the active emsdk's Emscripten. It needs
# the environment emsdk_env sets.
set(VCPKG_ENV_PASSTHROUGH_UNTRACKED EMSDK PATH)
if (NOT DEFINED ENV{EMSDK})
    message(FATAL_ERROR "EMSDK is not set: run Emscripten's emsdk_env first")
endif()

set(VCPKG_TARGET_ARCHITECTURE wasm32)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Emscripten)
set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "$ENV{EMSDK}/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake")
