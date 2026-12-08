# cmake -DMANIFEST=<wolfikano_renderer>/vcpkg.json -DBASELINE=<sha> [-DOUTPUT=<file>] -P HdWolfiPatchManifest.cmake
#
# Writes to OUTPUT (default: MANIFEST in place), only when the content changes.
#
# Aligns wolfikano_renderer's vcpkg manifest with the editor's so OpenUSD resolves to the
# identical package (same port version and same vcpkg ABI hash):
#   * builtin-baseline := editor baseline
#   * vulkan-loader gets the same WSI features the editor's "deploy" feature
#     enables (USD -> vulkan -> vulkan-loader, so loader features feed USD's ABI hash)
#   * usd gets the "python" feature, like the editor's manifest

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

# The editor builds usd with the "python" feature (scripting panel); the plugin
# must link the identical USD, so add it to wolfkano's usd dependency too.
string(JSON dep_count LENGTH "${manifest}" dependencies)
math(EXPR last "${dep_count} - 1")
foreach(index RANGE 0 ${last})
    string(JSON dep_type TYPE "${manifest}" dependencies ${index})
    if(NOT dep_type STREQUAL "OBJECT")
        continue()
    endif()
    string(JSON dep_name GET "${manifest}" dependencies ${index} name)
    if(NOT dep_name STREQUAL "usd")
        continue()
    endif()
    string(JSON feature_count ERROR_VARIABLE no_features LENGTH "${manifest}" dependencies ${index} features)
    if(no_features)
        set(feature_count 0)
        string(JSON manifest SET "${manifest}" dependencies ${index} features "[]")
    endif()
    set(has_python FALSE)
    if(feature_count GREATER 0)
        math(EXPR last_feature "${feature_count} - 1")
        foreach(feature_index RANGE 0 ${last_feature})
            string(JSON feature GET "${manifest}" dependencies ${index} features ${feature_index})
            if(feature STREQUAL "python")
                set(has_python TRUE)
            endif()
        endforeach()
    endif()
    if(NOT has_python)
        string(JSON manifest SET "${manifest}" dependencies ${index} features ${feature_count} [["python"]])
    endif()
endforeach()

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
