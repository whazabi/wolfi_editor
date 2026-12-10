cmake_minimum_required(VERSION 3.26)

# WOLFI_PORTABLE builds a relocatable install tree for `make deploy`:
# no absolute source/build paths are baked in and RUNPATH is $ORIGIN.
option(WOLFI_PORTABLE "Build a relocatable, deployable install tree" OFF)
option(WOLFI_WITH_HDWOLFI "Bundle the HdWolfi Hydra render plugin (requires WOLFI_PORTABLE)" OFF)

# Before project(): vcpkg installs dependencies there and must see the overlay
# ports. deploy/vcpkg-ports holds the usd port with the "python" feature (the
# scripting panel needs the pxr Python bindings), so every build uses it.
list(APPEND VCPKG_OVERLAY_PORTS "${CMAKE_CURRENT_SOURCE_DIR}/deploy/vcpkg-ports")
list(REMOVE_DUPLICATES VCPKG_OVERLAY_PORTS)

# Deploy builds always use MaterialX as HdWolfi needs it (deploy/vcpkg-ports/materialx,
# "hdwolfi" manifest feature), with or without HdWolfi, so both variants share
# one MaterialX and one USD build in vcpkg's binary cache.
if(WOLFI_PORTABLE OR WOLFI_WITH_HDWOLFI)
    list(APPEND VCPKG_MANIFEST_FEATURES hdwolfi)
endif()
if(WOLFI_WITH_HDWOLFI)
    include(cmake/HdWolfiVcpkg.cmake)
endif()

set(WOLFI_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${WOLFI_MANIFEST}")
file(READ "${WOLFI_MANIFEST}" WOLFI_MANIFEST_JSON)
string(JSON WOLFI_APP_NAME GET "${WOLFI_MANIFEST_JSON}" "$app-name")
string(JSON WOLFI_EDITOR_VERSION GET "${WOLFI_MANIFEST_JSON}" version)

if(NOT WOLFI_APP_NAME MATCHES "^[A-Za-z0-9][A-Za-z0-9_-]*$")
    message(FATAL_ERROR "Set $app-name in vcpkg.json to a name using letters, digits, hyphens, or underscores, starting with a letter or digit.")
endif()

project("${WOLFI_APP_NAME}" VERSION "${WOLFI_EDITOR_VERSION}" LANGUAGES CXX)

configure_file(src/app/BuildInfo.h.in generated/app/BuildInfo.h @ONLY)
file(CONFIGURE OUTPUT app-name.txt CONTENT "@PROJECT_NAME@\n" @ONLY)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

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
# pxrConfig.cmake (usd[python]) sets Python3_EXECUTABLE to a path with an
# unexpanded ${VCPKG_IMPORT_PREFIX}; FindPython then falls back to any python3
# on PATH, whose version does not match vcpkg's libpython. Point it at
# vcpkg's interpreter first (pxrConfig keeps a value that is already set).
if(NOT DEFINED Python3_EXECUTABLE AND DEFINED VCPKG_INSTALLED_DIR)
    if(WIN32)
        set(_wolfi_vcpkg_python "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/python3/python.exe")
    else()
        set(_wolfi_vcpkg_python "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/python3/python3")
    endif()
    if(EXISTS "${_wolfi_vcpkg_python}")
        set(Python3_EXECUTABLE "${_wolfi_vcpkg_python}")
    endif()
endif()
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

# Embedded Python for the Scripting panel: vcpkg's python3 (the find module
# wrapper pins it to the vcpkg install), and USD built with its Python
# bindings (usd manifest feature "python", deploy/vcpkg-ports/usd).
# pxrConfig.cmake already ran find_package(Python3 COMPONENTS Development),
# which provides Python3::Python (embedding included). A second lookup with
# other components breaks re-configuring (FindPython vs. vcpkg's wrapper).
if(NOT TARGET Python3::Python OR NOT Python3_VERSION_MAJOR)
    message(FATAL_ERROR "Python3::Python was not provided by the pxr package (usd[python] required).")
endif()
# Root of the vcpkg installed tree for the active triplet (pxr_DIR = <root>/share/pxr).
get_filename_component(WOLFI_VCPKG_ROOT "${pxr_DIR}/../.." ABSOLUTE)
if(NOT EXISTS "${WOLFI_VCPKG_ROOT}/lib/python/pxr/__init__.py")
    message(FATAL_ERROR "The Scripting panel needs OpenUSD with Python bindings (usd[python]); "
        "no pxr package found in ${WOLFI_VCPKG_ROOT}/lib/python.")
endif()
set(WOLFI_PYTHON_VERSION "${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}")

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

# Deploy builds get slangc from vcpkg (manifest feature "deploy", host tool).
# vcpkg only exposes the host triplet when it is passed in (make.ps1 does;
# on Linux vcpkg picks its default internally), so otherwise search every
# installed triplet's tools.
set(_WOLFI_VCPKG_SLANG_TOOLS "")
if(DEFINED VCPKG_INSTALLED_DIR)
    if(DEFINED VCPKG_HOST_TRIPLET AND NOT VCPKG_HOST_TRIPLET STREQUAL "")
        set(_WOLFI_VCPKG_SLANG_TOOLS "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/shader-slang")
    else()
        file(GLOB _WOLFI_VCPKG_SLANG_TOOLS LIST_DIRECTORIES true
            "${VCPKG_INSTALLED_DIR}/*/tools/shader-slang")
    endif()
endif()
find_program(SLANGC_EXECUTABLE NAMES slangc
    HINTS "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK}/Bin" ${_WOLFI_VCPKG_SLANG_TOOLS})

if(NOT SLANGC_EXECUTABLE)
    message(FATAL_ERROR "slangc was not found. Install the Vulkan SDK (which ships slangc) or add slangc to PATH.")
endif()

# Each .slang file compiles to one SPIR-V module holding all of its entry points
# (vertexMain and/or fragmentMain).
set(WOLFI_SHADER_SOURCES
    src/render/shaders/panel_rect.slang
    src/render/shaders/panel_text.slang
    src/render/shaders/panel_image.slang
    src/render/shaders/viewport_composite.slang
)

set(WOLFI_SHADER_OUTPUTS)
foreach(SHADER_SOURCE IN LISTS WOLFI_SHADER_SOURCES)
    get_filename_component(SHADER_NAME "${SHADER_SOURCE}" NAME_WE)
    set(SHADER_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/shaders/${SHADER_NAME}.spv")

    add_custom_command(
        OUTPUT "${SHADER_OUTPUT}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
        COMMAND "${SLANGC_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/${SHADER_SOURCE}"
                -target spirv
                -fvk-use-entrypoint-name
                -o "${SHADER_OUTPUT}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${SHADER_SOURCE}"
        VERBATIM
    )

    list(APPEND WOLFI_SHADER_OUTPUTS "${SHADER_OUTPUT}")
endforeach()

add_custom_target(wolfikano-shaders ALL DEPENDS ${WOLFI_SHADER_OUTPUTS})

add_executable(wolfikano
    src/main.cpp
    src/app/EditorApplication.cpp
    src/app/Workspace.cpp
    src/app/WorkspaceLayouts.cpp
    src/app/EditorApplication.h
    src/app/PluginPathResolver.cpp
    src/app/PluginPathResolver.h
    src/app/RuntimePaths.cpp
    src/app/RuntimePaths.h
    src/app/Workspace.h
    src/app/WorkspaceLayouts.h
    src/geometry/Bounds.h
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
    src/render/hydra/cameraLight.h
    src/render/hydra/renderParams.h
    src/render/hydra/rendererSettings.h
    src/render/hydra/api.h
    src/render/hydra/version.h
    src/render/viewport/LocalViewportBackend.cpp
    src/render/viewport/LocalViewportBackend.h
    src/render/viewport/ViewportBackend.h
    src/render/viewport/ViewportBackendRegistry.cpp
    src/render/viewport/ViewportBackendRegistry.h
    src/scene/StageEditing.cpp
    src/scene/StageEditing.h
    src/scene/StageSelection.cpp
    src/scene/StageSelection.h
    src/scene/PlaybackState.cpp
    src/scene/PlaybackState.h
    src/scene/StageLightTracker.cpp
    src/scene/StageLightTracker.h
    src/scene/StageLoader.cpp
    src/scene/StageLoader.h
    src/scene/StageReferencing.cpp
    src/scene/StageReferencing.h
    src/ui/View.cpp
    src/ui/View.h
    src/ui/ViewLayout.cpp
    src/ui/ViewLayout.h
    src/ui/Panel.cpp
    src/ui/PanelFactory.h
    src/ui/PanelFactory.cpp
    src/ui/Panel.h
    src/ui/MenuBar.cpp
    src/ui/MenuBar.h
    src/ui/ContextMenu.cpp
    src/ui/ContextMenu.h
    src/ui/KeyboardShortcuts.cpp
    src/ui/KeyboardShortcuts.h
    src/ui/HelpDialog.cpp
    src/ui/HelpDialog.h
    src/ui/DialogStyle.h
    src/ui/ModalDialog.cpp
    src/ui/ModalDialog.h
    src/ui/PreferencesDialog.cpp
    src/ui/PreferencesDialog.h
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
    src/ui/panels/UsdNodeGraphLayout.h
    src/ui/panels/UsdNodeGraphLayout.cpp
    src/ui/panels/PlaybackPanel.h
    src/ui/panels/PlaybackPanel.cpp
    src/ui/elements/button/Button.h
    src/ui/elements/button/Button.cpp
    src/ui/elements/BaseElement.h
    src/ui/elements/BaseElement.cpp
    src/ui/elements/button/DropdownButton.h
    src/ui/elements/button/DropdownButton.cpp
    src/ui/elements/button/Checkbox.h
    src/ui/elements/button/Checkbox.cpp
    src/ui/elements/slider/Slider.h
    src/ui/elements/slider/Slider.cpp
    src/ui/functions/Search.h
    src/ui/functions/Search.cpp
    src/ui/functions/Clipboard.h
    src/ui/functions/Clipboard.cpp
    src/ui/functions/PanelSearch.h
    src/ui/functions/PanelSearch.cpp
    src/ui/functions/SearchBar.h
    src/ui/functions/SearchBar.cpp
    src/text/Utf8.h
    src/ui/functions/CodeEditor.h
    src/ui/functions/CodeEditor.cpp
    src/ui/functions/Keys.h
    src/ui/functions/TextClipboard.h
    src/ui/functions/TextClipboard.cpp
    src/ui/panels/ScriptingPanel.h
    src/ui/panels/ScriptingPanel.cpp
    src/app/Settings.h
    src/app/Settings.cpp
    src/app/RendererSettings.h
    src/app/RendererSettings.cpp
    src/scripting/PythonEnvironment.h
    src/scripting/PythonEnvironment.cpp
    src/scripting/PythonHost.h
    src/scripting/PythonHost.cpp
    src/logging/Logger.cpp
    src/logging/Logger.h
)

add_dependencies(wolfikano wolfikano-shaders)

target_compile_definitions(wolfikano PRIVATE
    NOMINMAX
    WOLFIHYDRA_EXPORTS
    WOLFI_PYTHON_VERSION_MAJOR=${Python3_VERSION_MAJOR}
    WOLFI_PYTHON_VERSION_MINOR=${Python3_VERSION_MINOR}
    WOLFI_PYTHON_EXECUTABLE_NAME="python${WOLFI_PYTHON_VERSION}"
)

# Dev builds fall back to the source/build trees for assets and shaders.
# Portable builds resolve them next to the executable only (src/app/RuntimePaths.cpp).
if(NOT WOLFI_PORTABLE)
    target_compile_definitions(wolfikano PRIVATE
        WOLFI_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
        WOLFI_SHADER_DIR="${CMAKE_CURRENT_BINARY_DIR}/shaders"
    )
    # Python runs straight from the vcpkg tree. The interpreter is always the
    # release build (see the Python3::Python link below); the pxr modules must
    # match the USD libraries of the configuration.
    if(WIN32)
        set(_wolfi_python_home "${WOLFI_VCPKG_ROOT}/tools/python3")
        set(_wolfi_python_exe "${WOLFI_VCPKG_ROOT}/tools/python3/python.exe")
    else()
        set(_wolfi_python_home "${WOLFI_VCPKG_ROOT}")
        set(_wolfi_python_exe "${WOLFI_VCPKG_ROOT}/tools/python3/python${WOLFI_PYTHON_VERSION}")
    endif()
    target_compile_definitions(wolfikano PRIVATE
        WOLFI_PYTHON_HOME="${_wolfi_python_home}"
        WOLFI_PYTHON_EXECUTABLE="${_wolfi_python_exe}"
        WOLFI_PXR_PYTHON_DIR="${WOLFI_VCPKG_ROOT}/$<$<CONFIG:Debug>:debug/>lib/python"
    )
endif()

if(WIN32)
    # Application icon for Explorer, the taskbar and the window title bar.
    target_sources(wolfikano PRIVATE src/app.rc)
    target_compile_definitions(wolfikano PRIVATE
        VK_USE_PLATFORM_WIN32_KHR
        WIN32_LEAN_AND_MEAN
    )
endif()

target_link_libraries(wolfikano PRIVATE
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

# The embedded interpreter. Debug editor builds still use the release Python:
# vcpkg's debug python3 is a --with-pydebug build (different ABI, "d" suffixed
# extension modules) that USD's bindings are not built against.
set_property(TARGET Python3::Python PROPERTY MAP_IMPORTED_CONFIG_DEBUG Release)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # FindPython does not propagate libutil, which provides Python's
    # pseudo-terminal functions on glibc older than 2.34.
    target_link_libraries(Python3::Python INTERFACE util)
endif()
if(UNIX AND NOT APPLE)
    # libpython is static (vcpkg). Link all of it and export its symbols: USD's
    # bindings (built with PXR_PY_UNDEFINED_DYNAMIC_LOOKUP), the standard
    # library's extension modules and pip-installed packages resolve the
    # Python C API from the executable.
    target_link_libraries(wolfikano PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Python3::Python>")
    set_target_properties(wolfikano PROPERTIES ENABLE_EXPORTS ON)
else()
    target_link_libraries(wolfikano PRIVATE Python3::Python)
endif()

if((UNIX AND NOT APPLE) OR (WIN32 AND NOT WOLFI_PORTABLE AND
    (EXISTS "${pxr_DIR}/../../lib/usd" OR EXISTS "${pxr_DIR}/../../debug/lib/usd")))
    add_custom_command(TARGET wolfikano POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${pxr_DIR}/../../$<$<CONFIG:Debug>:debug/>lib/usd"
            "$<TARGET_FILE_DIR:wolfikano>/usd"
        COMMENT "Copying USD plugin data to output directory"
    )
endif()

if(((WIN32 AND NOT WOLFI_PORTABLE) OR (UNIX AND NOT APPLE)) AND
    (EXISTS "${pxr_DIR}/../../plugin/usd" OR EXISTS "${pxr_DIR}/../../debug/plugin/usd"))
    add_custom_command(TARGET wolfikano POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${pxr_DIR}/../../$<$<CONFIG:Debug>:debug/>plugin/usd"
            "$<TARGET_FILE_DIR:wolfikano>/usd"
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
    add_custom_command(TARGET wolfikano POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DUSD_LIB_DIR=${pxr_DIR}/../../$<$<CONFIG:Debug>:debug/>lib"
            "-DOUT_DIR=$<TARGET_FILE_DIR:wolfikano>"
            -P "${CMAKE_BINARY_DIR}/cmake/link_usd_libs.cmake"
        COMMENT "Creating USD shared library symlinks in output directory"
    )
endif()

# USD bin/ only exists on some platforms/configurations (e.g. Windows).
# Skip the copy when the directory is absent to avoid a post-build error.
if(NOT (WIN32 AND WOLFI_PORTABLE) AND
    (EXISTS "${pxr_DIR}/../../bin" OR EXISTS "${pxr_DIR}/../../debug/bin"))
    add_custom_command(TARGET wolfikano POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${pxr_DIR}/../../$<$<CONFIG:Debug>:debug/>bin"
            "$<TARGET_FILE_DIR:wolfikano>"
        COMMENT "Copying USD runtime DLLs to output directory"
    )
endif()

# On Linux, USD caches HGI_ENABLE_VULKAN during shared-library init (before
# main runs).  The env var must therefore be set before the process starts.
# Generate a thin launcher script next to the binary so developers can use
# it directly or in IDE run configurations.
if(UNIX AND NOT APPLE)
    set(WOLFI_LAUNCHER_EXECUTABLE "${PROJECT_NAME}")
    configure_file(deploy/linux/launcher.sh.in "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.sh"
        @ONLY
        FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
    )
endif()

target_include_directories(wolfikano PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)

set_target_properties(wolfikano PROPERTIES
    OUTPUT_NAME "${PROJECT_NAME}"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)

if(WOLFI_PORTABLE)
    include(cmake/Deploy.cmake)
elseif(WOLFI_WITH_HDWOLFI)
    message(FATAL_ERROR "WOLFI_WITH_HDWOLFI requires WOLFI_PORTABLE=ON (use `make deploy HDWOLFI=1`).")
endif()
