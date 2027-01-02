vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO adel-elmala/rasm
    REF "v${VERSION}"
    SHA512 6e7303a41dfeb2c1588b46f581e5397037d93e8339b7fd34f16139567d3f2d7296e64289f411bcc79216938df1dbc59d8fbaf287598a1301d7b0200d44f9f2e0
    HEAD_REF main
)

vcpkg_check_features(OUT_FEATURE_OPTIONS FEATURE_OPTIONS
    FEATURES
        d3d12   RASM_D3D12
        imgui   RASM_IMGUI
        metal   RASM_METAL
        slang   RASM_SLANG
        webgpu  RASM_WEBGPU
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        ${FEATURE_OPTIONS}
        # RASM finds the Agility SDK's DLLs through it, which a port's build does not define.
        "-DVCPKG_INSTALLED_DIR=${_VCPKG_INSTALLED_DIR}"
        -DRASM_TRACY=OFF
        -DRASM_C_API=OFF
        -DRASM_BUILD_EXAMPLES=OFF
        -DRASM_BUILD_GAME=OFF
        -DRASM_BUILD_TESTS=OFF
        -DRASM_BUILD_VIEWER=OFF
        -DRASM_BUILD_TOOLS=OFF
        -DRASM_INSTALL=ON
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/rasm)
vcpkg_copy_pdbs()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include" "${CURRENT_PACKAGES_DIR}/debug/share")

file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/usage" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
