set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_PLATFORM_TOOLSET v143)

# Avoid a separate unsigned hidapi.dll in the portable and installer packages.
if(PORT STREQUAL "hidapi")
    set(VCPKG_LIBRARY_LINKAGE static)
endif()
