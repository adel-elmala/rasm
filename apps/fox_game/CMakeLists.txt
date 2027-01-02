# The fox game (README.md): a small game on rasm::rasm and its public headers alone. Its rules and its level are parts of
# their own, which tests/foxGameTests.cpp also plays. It takes the examples' run flags (examples/exampleArgs.h), so a
# script can run it without a window.
include(RasmRuntimeDlls)

# miniaudio mixes and plays the game's sounds. It is the game's own: RASM has no sound. It loads the system's audio
# library at run time, so there is nothing to link but the threads and the math it calls on Linux. MA_NO_NULL: without a
# device the game says so, in place of a pretended one that takes the sound.
find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)
find_package(Threads REQUIRED)

add_executable(rasm_fox_game main.cpp effects.cpp followCamera.cpp game.cpp gameSounds.cpp level.cpp miniaudioImpl.cpp scenery.cpp shades.cpp synth.cpp)
target_link_libraries(rasm_fox_game PRIVATE rasm::rasm Threads::Threads ${CMAKE_DL_LIBS} $<$<PLATFORM_ID:Linux>:m>)
target_include_directories(rasm_fox_game PRIVATE "${PROJECT_SOURCE_DIR}/examples")
target_include_directories(rasm_fox_game SYSTEM PRIVATE ${MINIAUDIO_INCLUDE_DIR})
target_compile_definitions(rasm_fox_game PRIVATE MA_NO_DECODING MA_NO_GENERATION MA_NO_NULL)
if (RASM_EXAMPLE_PORTABLE)
    # Its download (tools/package_examples.py): the assets, the shaders and the libraries are beside the program.
    target_compile_definitions(rasm_fox_game PRIVATE RASM_EXAMPLE_PORTABLE RASM_EXAMPLE_ASSET_ROOT="assets" RASM_EXAMPLE_SHADER_DIR="shaders")
    if (UNIX)
        set_target_properties(rasm_fox_game PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$<IF:$<PLATFORM_ID:Darwin>,@loader_path,$ORIGIN>")
    endif()
else()
    target_compile_definitions(rasm_fox_game PRIVATE RASM_EXAMPLE_ASSET_ROOT="${PROJECT_SOURCE_DIR}/assets" RASM_EXAMPLE_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders")
endif()
rasm_copy_runtime_dlls(rasm_fox_game)
