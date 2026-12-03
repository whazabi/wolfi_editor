cmake_minimum_required(VERSION 3.26)

project(wolfi-editor VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# WOLFI_PORTABLE builds a relocatable install tree for `make deploy`:
# no absolute source/build paths are baked in and RUNPATH is $ORIGIN.
option(WOLFI_PORTABLE "Build a relocatable, deployable install tree" OFF)
option(WOLFI_WITH_HDWOLFI "Bundle the HdWolfi Hydra render plugin (requires WOLFI_PORTABLE)" OFF)

find_package(Vulkan REQUIRED)

# The default vcpkg Vulkan loader is built without Xlib WSI support, so
# libusd_hgiVulkan's reference to vkGetPhysicalDeviceXlibPresentationSupportKHR
# goes unresolved. Dev builds link the system loader, which includes Xlib WSI.
# Portable builds enable the vcpkg manifest feature "deploy" instead, which
# builds the vcpkg loader with Xlib/XCB WSI; only its soname is recorded, so
# the host's libvulkan.so.1 is used at runtime.
if(UNIX AND NOT APPLE AND NOT WOLFI_PORTABLE AND TARGET Vulkan::Vulkan)
    find_library(_WOLFI_SYSTEM_VULKAN vulkan
        PATHS /usr/lib/x86_64-linux-gnu /usr/lib /usr/local/lib
        NO_DEFAULT_PATH)
    if(_WOLFI_SYSTEM_VULKAN)
        set_target_properties(Vulkan::Vulkan PROPERTIES
            IMPORTED_LOCATION "${_WOLFI_SYSTEM_VULKAN}")
    endif()
    unset(_WOLFI_SYSTEM_VULKAN CACHE)
endif()

find_package(glfw3 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(msdfgen CONFIG REQUIRED)
find_package(NanoSVG CONFIG REQUIRED)
find_package(PNG REQUIRED)
find_package(pxr REQUIRED)
if(PXR_VERSION LESS 2608)
    message(FATAL_ERROR "Wolfi Hydra requires OpenUSD 26.08 or newer (found ${PXR_VERSION}).")
endif()

foreach(hydra_target hd hdx hgiVulkan usdImaging)
    if(NOT TARGET ${hydra_target})
        message(FATAL_ERROR "Hydra rendering requires the USD target '${hydra_target}', but it was not exported by the configured pxr package.")
    endif()
endforeach()

if(NOT TARGET usdUI)
    message(FATAL_ERROR "Graph panels require the USD target 'usdUI', but it was not exported by the configured pxr package.")
endif()

if(NOT TARGET usdShade)
    message(FATAL_ERROR "Material graph panels require the USD target 'usdShade', but it was not exported by the configured pxr package.")
endif()

set(WOLFI_MSDFGEN_LIBS)
if(TARGET msdfgen::msdfgen)
    list(APPEND WOLFI_MSDFGEN_LIBS msdfgen::msdfgen)
else()
    foreach(msdf_target
        msdfgen::msdfgen-ext
        msdfgen::msdfgen-core
        msdfgen::msdfgen_full
    )
        if(TARGET ${msdf_target})
            list(APPEND WOLFI_MSDFGEN_LIBS ${msdf_target})
        endif()
    endforeach()
endif()

if(NOT WOLFI_MSDFGEN_LIBS)
    message(FATAL_ERROR "Could not find usable imported msdfgen targets after find_package(msdfgen CONFIG REQUIRED).")
endif()

# Deploy builds get glslang from vcpkg (manifest feature "deploy", host tool).
set(_WOLFI_VCPKG_GLSLANG_TOOLS "")
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_HOST_TRIPLET)
    set(_WOLFI_VCPKG_GLSLANG_TOOLS "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/glslang")
endif()
find_program(GLSLC_EXECUTABLE NAMES glslc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/Bin32")
find_program(GLSLANG_VALIDATOR_EXECUTABLE NAMES glslangValidator glslang
    HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/Bin32" ${_WOLFI_VCPKG_GLSLANG_TOOLS})

if(NOT GLSLC_EXECUTABLE AND NOT GLSLANG_VALIDATOR_EXECUTABLE)
    message(FATAL_ERROR "Neither glslc nor glslangValidator was found. Install the Vulkan SDK shader tools.")
endif()

set(WOLFI_SHADER_SOURCES
    src/render/shaders/panel_rect.vert
    src/render/shaders/panel_rect.frag
    src/render/shaders/panel_text.vert
    src/render/shaders/panel_text.frag
    src/render/shaders/panel_image.vert
    src/render/shaders/panel_image.frag
    src/render/shaders/composite.vert
    src/render/shaders/composite.frag
    src/render/shaders/viewport_composite.frag
)

set(WOLFI_SHADER_OUTPUTS)
foreach(SHADER_SOURCE IN LISTS WOLFI_SHADER_SOURCES)
    get_filename_component(SHADER_NAME "${SHADER_SOURCE}" NAME)
    set(SHADER_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/shaders/${SHADER_NAME}.spv")

    if(GLSLC_EXECUTABLE)
        add_custom_command(
            OUTPUT "${SHADER_OUTPUT}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
            COMMAND "${GLSLC_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/${SHADER_SOURCE}" -o "${SHADER_OUTPUT}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${SHADER_SOURCE}"
            VERBATIM
        )
    else()
        add_custom_command(
            OUTPUT "${SHADER_OUTPUT}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
            COMMAND "${GLSLANG_VALIDATOR_EXECUTABLE}" -V "${CMAKE_CURRENT_SOURCE_DIR}/${SHADER_SOURCE}" -o "${SHADER_OUTPUT}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${SHADER_SOURCE}"
            VERBATIM
        )
    endif()

    list(APPEND WOLFI_SHADER_OUTPUTS "${SHADER_OUTPUT}")
endforeach()

add_custom_target(wolfi-editor-shaders ALL DEPENDS ${WOLFI_SHADER_OUTPUTS})

add_executable(wolfi-editor
    src/main.cpp
    src/app/EditorApplication.cpp
    src/app/Workspace.cpp
    src/app/EditorApplication.h
    src/app/PluginPathResolver.cpp
    src/app/PluginPathResolver.h
    src/app/RuntimePaths.cpp
    src/app/RuntimePaths.h
    src/app/Workspace.h
    src/render/DrawCommands.h
    src/render/ImageLoader.cpp
    src/render/ImageLoader.h
    src/render/Vma.cpp
    src/render/VulkanDevice.cpp
    src/render/VulkanDevice.h
    src/render/graph/GraphInteraction.cpp
    src/render/graph/GraphInteraction.h
    src/render/graph/GraphLayout.cpp
    src/render/graph/GraphLayout.h
    src/render/graph/GraphModel.cpp
    src/render/graph/GraphModel.h
    src/render/graph/GraphRenderer.cpp
    src/render/graph/GraphRenderer.h
    src/render/hydra/HydraEngine.cpp
    src/render/hydra/HydraEngine.h
    src/render/hydra/renderParams.h
    src/render/hydra/rendererSettings.h
    src/render/hydra/api.h
    src/render/hydra/version.h
    src/scene/StageEditing.cpp
    src/scene/StageEditing.h
    src/scene/StageSelection.cpp
    src/scene/StageSelection.h
    src/scene/PlaybackState.cpp
    src/scene/PlaybackState.h
    src/scene/StageLoader.cpp
    src/scene/StageLoader.h
    src/scene/StageReferencing.cpp
    src/scene/StageReferencing.h
    src/ui/View.cpp
    src/ui/View.h
    src/ui/Panel.cpp
    src/ui/Panel.h
    src/ui/MenuBar.cpp
    src/ui/MenuBar.h
    src/ui/ContextMenu.cpp
    src/ui/ContextMenu.h
    src/ui/KeyboardShortcuts.cpp
    src/ui/KeyboardShortcuts.h
    src/ui/ShortcutsDialog.cpp
    src/ui/ShortcutsDialog.h
    src/ui/FileDialog.cpp
    src/ui/FileDialog.h
    src/ui/Icons.h
    src/ui/panels/LogPanel.cpp
    src/ui/panels/LogPanel.h
    src/ui/panels/Viewport.h
    src/ui/panels/Viewport.cpp
    src/ui/panels/PropertiesPanel.h
    src/ui/panels/PropertiesPanel.cpp
    src/ui/panels/GraphPanel.h
    src/ui/panels/GraphPanel.cpp
    src/ui/panels/StageGraphPanel.h
    src/ui/panels/StageGraphPanel.cpp
    src/ui/panels/MaterialGraphPanel.h
    src/ui/panels/MaterialGraphPanel.cpp
    src/ui/panels/PlaybackPanel.h
    src/ui/panels/PlaybackPanel.cpp
    src/ui/button/Button.h
    src/ui/button/Button.cpp
    src/ui/button/DropdownButton.h
    src/ui/button/DropdownButton.cpp
    src/ui/button/Checkbox.h
    src/ui/button/Checkbox.cpp
    src/ui/functions/Search.h
    src/ui/functions/Search.cpp
    src/ui/functions/Clipboard.h
    src/ui/functions/Clipboard.cpp
    src/ui/functions/PanelSearch.h
    src/ui/functions/PanelSearch.cpp
    src/ui/functions/SearchBar.h
    src/ui/functions/SearchBar.cpp
    src/logging/Logger.cpp
    src/logging/Logger.h
)

add_dependencies(wolfi-editor wolfi-editor-shaders)

target_compile_definitions(wolfi-editor PRIVATE
    NOMINMAX
    WOLFIHYDRA_EXPORTS
)

# Dev builds fall back to the source/build trees for assets and shaders.
# Portable builds resolve them next to the executable only (src/app/RuntimePaths.cpp).
if(NOT WOLFI_PORTABLE)
    target_compile_definitions(wolfi-editor PRIVATE
        WOLFI_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
        WOLFI_SHADER_DIR="${CMAKE_CURRENT_BINARY_DIR}/shaders"
    )
endif()

if(WIN32)
    target_compile_definitions(wolfi-editor PRIVATE
        VK_USE_PLATFORM_WIN32_KHR
        WIN32_LEAN_AND_MEAN
    )
endif()

target_link_libraries(wolfi-editor PRIVATE
    Vulkan::Vulkan
    glfw
    glm::glm
    hd
    hdx
    hgiVulkan
    usdImaging
    usdUI
    usdShade
    ${WOLFI_MSDFGEN_LIBS}
    NanoSVG::nanosvg
    NanoSVG::nanosvgrast
    PNG::PNG
    ${PXR_LIBRARIES}
)

if((UNIX AND NOT APPLE) OR (WIN32 AND NOT WOLFI_PORTABLE AND
    (EXISTS "${pxr_DIR}/../../lib/usd" OR EXISTS "${pxr_DIR}/../../debug/lib/usd")))
    add_custom_command(TARGET wolfi-editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${pxr_DIR}/../../$<$<CONFIG:Debug>:debug/>lib/usd"
            "$<TARGET_FILE_DIR:wolfi-editor>/usd"
        COMMENT "Copying USD plugin data to output directory"
    )
endif()

if(((WIN32 AND NOT WOLFI_PORTABLE) OR (UNIX AND NOT APPLE)) AND
    (EXISTS "${pxr_DIR}/../../plugin/usd" OR EXISTS "${pxr_DIR}/../../debug/plugin/usd"))
    add_custom_command(TARGET wolfi-editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${pxr_DIR}/../../$<$<CONFIG:Debug>:debug/>plugin/usd"
            "$<TARGET_FILE_DIR:wolfi-editor>/usd"
        COMMENT "Copying USD renderer plugin data to output directory"
    )
endif()

# On Linux, plugInfo.json files use relative LibraryPaths that resolve to the
# binary directory (e.g. "../../libusd_sdf.so").  Create symlinks (not copies)
# so that dlopen resolves to the same canonical inode already loaded via
# RUNPATH, avoiding duplicate-symbol crashes.
if(UNIX AND NOT APPLE)
    file(WRITE "${CMAKE_BINARY_DIR}/cmake/link_usd_libs.cmake"
        "file(GLOB _libs \"\${USD_LIB_DIR}/libusd*.so*\")\n"
        "foreach(_lib \${_libs})\n"
        "  get_filename_component(_name \"\${_lib}\" NAME)\n"
        "  execute_process(COMMAND \${CMAKE_COMMAND} -E create_symlink \"\${_lib}\" \"\${OUT_DIR}/\${_name}\")\n"
        "endforeach()\n"
    )
    add_custom_command(TARGET wolfi-editor POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DUSD_LIB_DIR=${pxr_DIR}/../../$<$<CONFIG:Debug>:debug/>lib"
            "-DOUT_DIR=$<TARGET_FILE_DIR:wolfi-editor>"
            -P "${CMAKE_BINARY_DIR}/cmake/link_usd_libs.cmake"
        COMMENT "Creating USD shared library symlinks in output directory"
    )
endif()

# USD bin/ only exists on some platforms/configurations (e.g. Windows).
# Skip the copy when the directory is absent to avoid a post-build error.
if(NOT (WIN32 AND WOLFI_PORTABLE) AND
    (EXISTS "${pxr_DIR}/../../bin" OR EXISTS "${pxr_DIR}/../../debug/bin"))
    add_custom_command(TARGET wolfi-editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${pxr_DIR}/../../$<$<CONFIG:Debug>:debug/>bin"
            "$<TARGET_FILE_DIR:wolfi-editor>"
        COMMENT "Copying USD runtime DLLs to output directory"
    )
endif()

# On Linux, USD caches HGI_ENABLE_VULKAN during shared-library init (before
# main runs).  The env var must therefore be set before the process starts.
# Generate a thin launcher script next to the binary so developers can use
# it directly or in IDE run configurations.
if(UNIX AND NOT APPLE)
    set(_WOLFI_LAUNCHER_CONTENT
        "#!/usr/bin/env bash\n"
        "export HGI_ENABLE_VULKAN=\"\${HGI_ENABLE_VULKAN:-1}\"\n"
        "exec \"$(dirname \"$0\")/wolfi-editor\" \"$@\"\n"
    )
    file(GENERATE
        OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/wolfi-editor.sh"
        CONTENT "#!/usr/bin/env bash\nexport HGI_ENABLE_VULKAN=\"\${HGI_ENABLE_VULKAN:-1}\"\nexec \"$(dirname \"$0\")/wolfi-editor\" \"$@\"\n"
        FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
    )
endif()

target_include_directories(wolfi-editor PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

set_target_properties(wolfi-editor PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)

if(WOLFI_PORTABLE)
    include(cmake/Deploy.cmake)
elseif(WOLFI_WITH_HDWOLFI)
    message(FATAL_ERROR "WOLFI_WITH_HDWOLFI requires WOLFI_PORTABLE=ON (use `make deploy HDWOLFI=1`).")
endif()
