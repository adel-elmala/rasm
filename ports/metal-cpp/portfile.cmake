# Apple's metal-cpp (no vcpkg port of its own): the headers of the macOS 26 release, the first with Metal 4, kept in
# their folders (Foundation/, Metal/, QuartzCore/), since they include each other by relative paths. Header-only: one
# file of the user defines the *_PRIVATE_IMPLEMENTATION macros (RASM: src/thirdparty_impl.cpp).
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO apple/metal-cpp
    REF release/metal-cpp_macOS26_iOS26
    SHA512 1842d939e49b4a3788bde7531c1aa977058d05378c238031fe886f4614bfb69be79a45b3f0018f3147283d8d04e57a25542570d98612f10f8b2c79252d4632b6
    HEAD_REF main
)

file(INSTALL "${SOURCE_PATH}/Foundation" "${SOURCE_PATH}/Metal" "${SOURCE_PATH}/QuartzCore" DESTINATION "${CURRENT_PACKAGES_DIR}/include/metal-cpp")
set(VCPKG_POLICY_EMPTY_PACKAGE enabled)
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE.txt")
