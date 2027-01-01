include(CMakePackageConfigHelpers)

if (RASM_TRACY)
    install(CODE "message(WARNING \"This RASM has the Tracy profiler in it, which listens on a TCP port while a program runs. Configure with -DRASM_TRACY=OFF before you ship it.\")")
endif()

set(RASM_INSTALL_CONFIG_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/rasm")
set(RASM_INSTALL_SHADER_DIR "${CMAKE_INSTALL_DATADIR}/rasm/shaders")

# Two export sets, so a renderer-only consumer (find_package(rasm COMPONENTS renderer)) loads rasm::renderer and needs
# none of rasm::rasm's dependencies.
install(TARGETS rasm_renderer EXPORT rasmRendererTargets FILE_SET HEADERS)
install(TARGETS rasm EXPORT rasmTargets)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/shaders/lib" "${PROJECT_SOURCE_DIR}/shaders/passes"
        DESTINATION "${RASM_INSTALL_SHADER_DIR}")
install(EXPORT rasmRendererTargets NAMESPACE rasm:: DESTINATION "${RASM_INSTALL_CONFIG_DIR}")
install(EXPORT rasmTargets NAMESPACE rasm:: DESTINATION "${RASM_INSTALL_CONFIG_DIR}")

# The vcpkg shared libraries the C API's libraries and rasm-cook load, and the ones those load (zstd for libktx on
# Windows, Slang's compiler on macOS too), from the build's configuration, go beside them. The Debug TracyClient.dll is
# in debug/bin/Debug (see RasmRuntimeDlls.cmake). On macOS and Linux the libraries look beside themselves.
set(rasm_vcpkg_dir "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(rasm_vcpkg_dir "${rasm_vcpkg_dir}/debug")
endif()
if (WIN32)
    set(rasm_vcpkg_libraries "${rasm_vcpkg_dir}/bin" "${rasm_vcpkg_dir}/bin/Debug")
    set(rasm_system_libraries "[Ss]ystem32")
else()
    set(rasm_vcpkg_libraries "${rasm_vcpkg_dir}/lib")
    set(rasm_system_libraries "^/usr/lib" "^/System/" "^/lib")
endif()

# rasm-cook as rasm::cook, which rasm_cook_assets (RasmCook.cmake) runs in a game's build, with its shared libraries.
if (RASM_BUILD_TOOLS)
    if (APPLE)
        set_target_properties(rasm-cook PROPERTIES INSTALL_RPATH "@executable_path/../${CMAKE_INSTALL_LIBDIR}")
    elseif (UNIX)
        set_target_properties(rasm-cook PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    endif()
    install(TARGETS rasm-cook EXPORT rasmCookTargets
            RUNTIME_DEPENDENCIES
                PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-" "^/usr/lib/" "^/System/"
                POST_EXCLUDE_REGEXES ${rasm_system_libraries}
                DIRECTORIES ${rasm_vcpkg_libraries}
            FRAMEWORK DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    # Loaded by Slang at run time, so RUNTIME_DEPENDENCIES does not see them: rasm-cook shaders --target dxil needs them.
    if (RASM_D3D12)
        install(FILES $<TARGET_FILE:Microsoft::DirectXShaderCompiler> $<TARGET_FILE_DIR:Microsoft::DirectXShaderCompiler>/dxil.dll
                DESTINATION "${CMAKE_INSTALL_BINDIR}")
    endif()
    install(EXPORT rasmCookTargets NAMESPACE rasm:: DESTINATION "${RASM_INSTALL_CONFIG_DIR}")
endif()

# The C API's shared libraries (find_package(rasm COMPONENTS c)), with what they need at run time beside them: the
# shaders, which a relative shaderDir finds next to the library under any host program (python.exe), and the vcpkg shared
# libraries they load (on every system). A C program needs nothing else, not even vcpkg.
if (RASM_C_API)
    if (WIN32)
        set(rasm_c_library_dir "${CMAKE_INSTALL_BINDIR}")
    else()
        set(rasm_c_library_dir "${CMAKE_INSTALL_LIBDIR}")
        if (APPLE)
            set_target_properties(rasm_c_renderer rasm_c PROPERTIES INSTALL_RPATH "@loader_path")
        else()
            set_target_properties(rasm_c_renderer rasm_c PROPERTIES INSTALL_RPATH "$ORIGIN")
        endif()
    endif()
    install(TARGETS rasm_c_renderer rasm_c EXPORT rasmCTargets
            RUNTIME_DEPENDENCIES
                # The system's own: by name before they are looked for (macOS keeps them in the dyld cache, not on
                # disk), and by the folder they were found in.
                PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-" "^/usr/lib/" "^/System/"
                POST_EXCLUDE_REGEXES ${rasm_system_libraries}
                DIRECTORIES ${rasm_vcpkg_libraries}
            FRAMEWORK DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            FILE_SET HEADERS)
    install(EXPORT rasmCTargets NAMESPACE rasm:: DESTINATION "${RASM_INSTALL_CONFIG_DIR}")
    # The D3D12 device loads the Agility SDK from a D3D12 folder beside the library that holds RASM.
    if (RASM_D3D12)
        install(FILES "${RASM_D3D12_CORE_DLL}" "${RASM_D3D12_LAYERS_DLL}"
                DESTINATION "${rasm_c_library_dir}/D3D12")
    endif()
    # An absolute RASM_SHADER_DIR is where the libraries look, wherever they are: nothing goes beside them then.
    if (NOT IS_ABSOLUTE "${RASM_SHADER_DIR}")
        install(DIRECTORY "${PROJECT_SOURCE_DIR}/shaders/lib" "${PROJECT_SOURCE_DIR}/shaders/passes"
                DESTINATION "${rasm_c_library_dir}/${RASM_SHADER_DIR}")
    endif()
endif()

# Slang loads its SPIR-V optimizer at run time, so RUNTIME_DEPENDENCIES does not see it: it goes beside Slang's library.
# Without it the installed libraries and rasm-cook log "failed to load downstream compiler 'spirv-opt'".
if (RASM_SLANG AND (RASM_BUILD_TOOLS OR RASM_C_API))
    find_package(slang CONFIG REQUIRED)
    if (WIN32)
        install(FILES $<TARGET_FILE:slang::slang-glslang> DESTINATION "${CMAKE_INSTALL_BINDIR}")
    else()
        install(FILES $<TARGET_FILE:slang::slang-glslang> DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    endif()
endif()

# The install prefix and the build tree each get a config, because their shaders are in different places.
set(RASM_PACKAGE_SHADER_DIR "${RASM_INSTALL_SHADER_DIR}")
configure_package_config_file("${PROJECT_SOURCE_DIR}/cmake/rasmConfig.cmake.in" "${PROJECT_BINARY_DIR}/install/rasmConfig.cmake"
                              INSTALL_DESTINATION "${RASM_INSTALL_CONFIG_DIR}"
                              PATH_VARS RASM_PACKAGE_SHADER_DIR)
write_basic_package_version_file("${PROJECT_BINARY_DIR}/rasmConfigVersion.cmake" COMPATIBILITY SameMinorVersion)
install(FILES "${PROJECT_BINARY_DIR}/install/rasmConfig.cmake" "${PROJECT_BINARY_DIR}/rasmConfigVersion.cmake" "${PROJECT_SOURCE_DIR}/cmake/Findlaszip.cmake"
              "${PROJECT_SOURCE_DIR}/cmake/RasmCook.cmake"
        DESTINATION "${RASM_INSTALL_CONFIG_DIR}")

# Lets another project use a build tree directly, by pointing rasm_DIR at it.
set(RASM_PACKAGE_SHADER_DIR "${PROJECT_SOURCE_DIR}/shaders")
configure_package_config_file("${PROJECT_SOURCE_DIR}/cmake/rasmConfig.cmake.in" "${PROJECT_BINARY_DIR}/rasmConfig.cmake"
                              INSTALL_DESTINATION "${PROJECT_BINARY_DIR}"
                              INSTALL_PREFIX "${PROJECT_BINARY_DIR}"
                              PATH_VARS RASM_PACKAGE_SHADER_DIR)
configure_file("${PROJECT_SOURCE_DIR}/cmake/Findlaszip.cmake" "${PROJECT_BINARY_DIR}/Findlaszip.cmake" COPYONLY)
configure_file("${PROJECT_SOURCE_DIR}/cmake/RasmCook.cmake" "${PROJECT_BINARY_DIR}/RasmCook.cmake" COPYONLY)
if (RASM_BUILD_TOOLS)
    export(EXPORT rasmCookTargets NAMESPACE rasm:: FILE "${PROJECT_BINARY_DIR}/rasmCookTargets.cmake")
endif()
export(EXPORT rasmRendererTargets NAMESPACE rasm:: FILE "${PROJECT_BINARY_DIR}/rasmRendererTargets.cmake")
export(EXPORT rasmTargets NAMESPACE rasm:: FILE "${PROJECT_BINARY_DIR}/rasmTargets.cmake")
if (RASM_C_API)
    export(EXPORT rasmCTargets NAMESPACE rasm:: FILE "${PROJECT_BINARY_DIR}/rasmCTargets.cmake")
endif()
