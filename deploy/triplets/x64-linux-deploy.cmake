# Release-only Linux triplet for `make deploy`.
# Static libraries (USD is forced shared by its port), dynamic CRT, no Debug
# variants: halves dependency build time and gives the deploy build its own
# vcpkg ABI hashes so it never mixes with the dev (x64-linux) cache.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)
set(VCPKG_BUILD_TYPE release)
