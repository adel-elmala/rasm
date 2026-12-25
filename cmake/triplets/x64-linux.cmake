# vcpkg's x64-linux triplet, plus build options for single ports. CMakePresets.json points VCPKG_OVERLAY_TRIPLETS here.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)

set(VCPKG_CMAKE_SYSTEM_NAME Linux)

# Tracy listens on 127.0.0.1 only. Listening on every interface makes the Windows (and macOS) firewall ask for
# network access the first time each executable runs. The profiler and tracy-capture on the same machine still connect.
if(PORT STREQUAL "tracy")
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS -DTRACY_ONLY_LOCALHOST=ON)
endif()

# libktx without its ETC software decoder (lib/etcdec.cxx, under Ericsson's license, which covers only OpenGL, OpenGL ES
# and WebGL products) and without OpenGL upload: RASM only transcodes on the CPU and never uploads through GL.
if(PORT STREQUAL "ktx")
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS -DKTX_FEATURE_ETC_UNPACK=OFF -DKTX_FEATURE_GL_UPLOAD=OFF)
endif()

# The x86-64 baseline, whatever the system's GCC builds for by default: a GCC that turns AVX on cannot compile libktx's SSE
# kernels, and its libraries would not run on an older CPU.
set(VCPKG_C_FLAGS "-march=x86-64")
set(VCPKG_CXX_FLAGS "-march=x86-64")
