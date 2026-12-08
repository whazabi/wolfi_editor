# cmake -DMANIFEST=<wolfikano_renderer>/vcpkg.json -DBASELINE=<sha> [-DOUTPUT=<file>] -P HdWolfiPatchManifest.cmake
#
# Writes to OUTPUT (default: MANIFEST in place), only when the content changes.
#
# Aligns wolfikano_renderer's vcpkg manifest with the editor's so OpenUSD resolves to the
# identical package (same port version and same vcpkg ABI hash):
#   * builtin-baseline := editor baseline
#   * vulkan-loader gets the same WSI features the editor's "deploy" feature
#     enables (USD -> vulkan -> vulkan-loader, so loader features feed USD's ABI hash)

foreach(required MANIFEST BASELINE)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "HdWolfiPatchManifest: ${required} not set")
    endif()
endforeach()

file(READ "${MANIFEST}" manifest)
string(JSON manifest SET "${manifest}" builtin-baseline "\"${BASELINE}\"")

# Drop any existing top-level vulkan-loader entry, then append ours.
string(JSON dep_count LENGTH "${manifest}" dependencies)
math(EXPR last "${dep_count} - 1")
foreach(index RANGE ${last} 0 -1)
    string(JSON dep_type TYPE "${manifest}" dependencies ${index})
    if(dep_type STREQUAL "STRING")
        string(JSON dep_name GET "${manifest}" dependencies ${index})
    else()
        string(JSON dep_name GET "${manifest}" dependencies ${index} name)
    endif()
    if(dep_name STREQUAL "vulkan-loader")
        string(JSON manifest REMOVE "${manifest}" dependencies ${index})
    endif()
endforeach()
string(JSON dep_count LENGTH "${manifest}" dependencies)
string(JSON manifest SET "${manifest}" dependencies ${dep_count}
    [[{"name": "vulkan-loader", "platform": "linux", "features": ["xcb", "xlib"]}]])

if(NOT DEFINED OUTPUT)
    set(OUTPUT "${MANIFEST}")
endif()
set(previous "")
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" previous)
endif()
if(NOT previous STREQUAL "${manifest}\n")
    file(WRITE "${OUTPUT}" "${manifest}\n")
endif()
message(STATUS "HdWolfi: vcpkg manifest pinned to baseline ${BASELINE}")
