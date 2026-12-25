cmake_minimum_required(VERSION 3.23)

# An application that uses an installed RASM. tools/check_install.py configures it once per component, each in a build
# folder of its own: renderer and rasm are C++ and find their dependencies through vcpkg's folder; c is plain C and is
# given only RASM's install folder.
set(RASM_CONSUMER "c" CACHE STRING "The component to use: renderer, rasm or c")

if (RASM_CONSUMER STREQUAL "c")
    project(rasm_consumer LANGUAGES C)
else()
    project(rasm_consumer LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

find_package(rasm 0.2 CONFIG REQUIRED COMPONENTS ${RASM_CONSUMER})

if (RASM_CONSUMER STREQUAL "c")
    add_executable(consumer_c "main.c")
    target_link_libraries(consumer_c PRIVATE rasm::c)
    add_executable(consumer_c_renderer "main.c")
    target_link_libraries(consumer_c_renderer PRIVATE rasm::c_renderer)
elseif (RASM_CONSUMER STREQUAL "renderer")
    add_executable(consumer_renderer "renderer.cpp")
    target_link_libraries(consumer_renderer PRIVATE rasm::renderer)
else()
    add_executable(consumer_rasm "engine.cpp")
    target_link_libraries(consumer_rasm PRIVATE rasm::rasm)
    # With vcpkg's toolchain (tools/check_port.py, which asks for d3d12 on Windows): the DLLs the build guide's
    # "With vcpkg" tells a Windows program to copy.
    if (WIN32 AND DEFINED VCPKG_INSTALLED_DIR)
        set(dlls "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
        add_custom_command(TARGET consumer_rasm POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:slang::slang-glslang> $<TARGET_FILE_DIR:consumer_rasm>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dlls}/dxcompiler.dll" "${dlls}/dxil.dll" $<TARGET_FILE_DIR:consumer_rasm>
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:consumer_rasm>/D3D12
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dlls}/D3D12Core.dll" $<TARGET_FILE_DIR:consumer_rasm>/D3D12)
    endif()
    # The installed rasm-cook (rasm::cook) cooks a model in this build, as a game's build does, with its libraries.
    if (TARGET rasm::cook)
        rasm_cook_assets(consumer_package SOURCE_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../assets" OUTPUT_DIR cooked QUALITY fast
                         MODELS models/obj/rubber_duck/rubber_duck.obj ALL)
    endif()
endif()
