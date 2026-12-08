# Install rules + CPack configuration for the relocatable deploy build.
#
# Layout (rooted at CMAKE_INSTALL_PREFIX, which on Linux
# is also the AppImage AppDir):
#   <app-name>.sh                launcher (Linux; run by the AppImage's AppRun)
#   share/applications, share/icons   desktop entry + icon (Linux)
#   VERSIONS.txt, licenses/
#   bin/<app-name>[.exe]         RUNPATH $ORIGIN
#   bin/<usd shared libs>        all of them: USD dlopens plugins beyond the link closure
#   bin/usd/                     USD plugInfo tree (LibraryPath ../../libusd_*.so -> bin/)
#   bin/plugins/usd/             USD renderer and file format plugins (Windows)
#   bin/plugins/hdWolfi/         optional HdWolfi render plugin
#   bin/shaders/, bin/assets/
#   bin/python/                  Python runtime of the Scripting panel (stdlib,
#                                interpreter) and USD's pxr package in python/usd/
#
# The executable layout matches what src/app/RuntimePaths.cpp and
# src/app/PluginPathResolver.cpp expect: everything is resolved relative to
# the executable directory.

include_guard(GLOBAL)

set(WOLFI_INSTALL_BIN_DIR "bin")

# Root of the vcpkg installed tree for the active triplet (pxr_DIR = <root>/share/pxr).
get_filename_component(WOLFI_DEPS_ROOT "${pxr_DIR}/../.." ABSOLUTE)

set_target_properties(wolfikano PROPERTIES
    INSTALL_RPATH "$ORIGIN"
)

if(UNIX AND NOT APPLE)
    # pxr's interface links pull in GL/EGL/GLES the editor never calls; drop
    # unused DT_NEEDED entries so the host needs fewer system libraries.
    target_link_options(wolfikano PRIVATE "LINKER:--as-needed")
endif()

# ---------------------------------------------------------------------------
# Libraries the deliverable must NOT ship: they belong to the host OS or the
# GPU driver stack. Bundling them breaks driver loading on newer distros.
# ---------------------------------------------------------------------------
if(WIN32)
    set(WOLFI_SYSTEM_LIB_PRE_EXCLUDES
        "^api-ms-.*" "^ext-ms-.*" "^vulkan-1\\.dll$"
        "^(hvsi|wpaxholder|pdmutilities)\\.dll$")
    set(WOLFI_SYSTEM_LIB_POST_EXCLUDES ".*[/\\\\][Ss]ystem32[/\\\\].*")
else()
    set(WOLFI_SYSTEM_LIB_PRE_EXCLUDES
        "^ld-linux" "^linux-vdso"
        "^libc\\.so" "^libm\\.so" "^libdl\\.so" "^libpthread\\.so" "^librt\\.so" "^libutil\\.so"
        "^libstdc\\+\\+\\.so" "^libgcc_s\\.so" "^libatomic\\.so"
        "^libvulkan\\.so"
        "^libGL" "^libOpenGL\\.so" "^libEGL\\.so" "^libGLdispatch\\.so" "^libGLX"
        "^libX" "^libxcb" "^libxkbcommon" "^libwayland" "^libdrm")
    set(WOLFI_SYSTEM_LIB_POST_EXCLUDES "^/lib" "^/usr/lib" "^/usr/local/lib")
endif()

# ---------------------------------------------------------------------------
# Executable + its link-time closure (everything not excluded above)
# ---------------------------------------------------------------------------
if(WIN32)
    if(NOT MSVC OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
        message(FATAL_ERROR "Windows deploy requires the x64 MSVC compiler.")
    endif()
    install(TARGETS wolfikano RUNTIME DESTINATION "${WOLFI_INSTALL_BIN_DIR}")
else()
    install(TARGETS wolfikano
        RUNTIME_DEPENDENCY_SET wolfi_runtime_deps
        RUNTIME DESTINATION "${WOLFI_INSTALL_BIN_DIR}"
    )
    install(RUNTIME_DEPENDENCY_SET wolfi_runtime_deps
        PRE_EXCLUDE_REGEXES ${WOLFI_SYSTEM_LIB_PRE_EXCLUDES}
        POST_EXCLUDE_REGEXES ${WOLFI_SYSTEM_LIB_POST_EXCLUDES}
        DIRECTORIES "${WOLFI_DEPS_ROOT}/lib" "${WOLFI_DEPS_ROOT}/bin"
        RUNTIME DESTINATION "${WOLFI_INSTALL_BIN_DIR}"
        LIBRARY DESTINATION "${WOLFI_INSTALL_BIN_DIR}"
    )
endif()

# ---------------------------------------------------------------------------
# All USD shared libraries + the USD plugin tree. USD loads plugins
# (hdStorm, hio*, ...) and their library dependencies at runtime via
# plugInfo.json, so the link-time closure above is not sufficient.
# ---------------------------------------------------------------------------
if(WIN32)
    file(GLOB WOLFI_USD_SHARED_LIBS "${WOLFI_DEPS_ROOT}/bin/*.dll")
    list(FILTER WOLFI_USD_SHARED_LIBS EXCLUDE REGEX "/[Vv][Uu][Ll][Kk][Aa][Nn]-1\\.dll$")
else()
    # MaterialX is shared too (deploy triplet) and only reached via USD plugins.
    file(GLOB WOLFI_USD_SHARED_LIBS
        "${WOLFI_DEPS_ROOT}/lib/libusd_*.so*" "${WOLFI_DEPS_ROOT}/lib/libMaterialX*.so*")
endif()
if(NOT WOLFI_USD_SHARED_LIBS)
    message(FATAL_ERROR "Deploy: no USD shared libraries found under ${WOLFI_DEPS_ROOT}")
endif()
install(FILES ${WOLFI_USD_SHARED_LIBS} DESTINATION "${WOLFI_INSTALL_BIN_DIR}")

if(WIN32)
    foreach(usd_tree bin/usd plugin/usd)
        if(NOT EXISTS "${WOLFI_DEPS_ROOT}/${usd_tree}/plugInfo.json")
            message(FATAL_ERROR "Deploy: missing OpenUSD metadata in ${WOLFI_DEPS_ROOT}/${usd_tree}")
        endif()
    endforeach()
    # Core manifest LibraryPaths point back to bin. The separately loaded
    # modules have LibraryPaths relative to their own plugin directory.
    install(DIRECTORY "${WOLFI_DEPS_ROOT}/bin/usd" DESTINATION "${WOLFI_INSTALL_BIN_DIR}"
        PATTERN "*.pdb" EXCLUDE)
    install(DIRECTORY "${WOLFI_DEPS_ROOT}/plugin/usd" DESTINATION "${WOLFI_INSTALL_BIN_DIR}/plugins"
        PATTERN "*.pdb" EXCLUDE)

    # The installed CMake may predate the selected MSVC toolset. Use the
    # active toolset's redistributable directory from vcvars64 instead.
    file(TO_CMAKE_PATH "$ENV{VCToolsRedistDir}" _wolfi_redist_dir)
    set(WOLFI_MSVC_CRT_DIR "" CACHE PATH "Directory containing the x64 redistributable MSVC CRT DLLs")
    set(_wolfi_crt_dir "${WOLFI_MSVC_CRT_DIR}")
    if(NOT _wolfi_crt_dir AND _wolfi_redist_dir)
        file(GLOB _wolfi_crt_dir "${_wolfi_redist_dir}/x64/Microsoft.VC*.CRT")
    endif()
    if(NOT EXISTS "${_wolfi_crt_dir}/vcruntime140.dll" OR
       NOT EXISTS "${_wolfi_crt_dir}/msvcp140.dll")
        message(FATAL_ERROR "Deploy: x64 MSVC redistributable DLLs not found. Run from an x64 Developer PowerShell or set WOLFI_MSVC_CRT_DIR.")
    endif()
    file(GLOB _wolfi_crt_dlls "${_wolfi_crt_dir}/*.dll")
    install(FILES ${_wolfi_crt_dlls} DESTINATION "${WOLFI_INSTALL_BIN_DIR}")
else()
    foreach(usd_plugin_root "${WOLFI_DEPS_ROOT}/lib/usd" "${WOLFI_DEPS_ROOT}/plugin/usd")
        if(IS_DIRECTORY "${usd_plugin_root}")
            install(DIRECTORY "${usd_plugin_root}/" DESTINATION "${WOLFI_INSTALL_BIN_DIR}/usd")
        endif()
    endforeach()
endif()

# ---------------------------------------------------------------------------
# Python runtime for the Scripting panel (see src/app/RuntimePaths.cpp):
#   Linux:   bin/python/bin/python3.X, bin/python/lib/python3.X/
#   Windows: bin/python/python.exe + python3X.dll, bin/python/Lib/, bin/python/DLLs/
#   both:    bin/python/usd/pxr/
# The stand-alone interpreter creates the user's venv (python -m venv).
# ---------------------------------------------------------------------------
set(_wolfi_python_version "${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}")
set(_wolfi_stdlib_excludes
    PATTERN "__pycache__" EXCLUDE
    PATTERN "site-packages" EXCLUDE
    PATTERN "test" EXCLUDE
    PATTERN "tests" EXCLUDE
    PATTERN "idlelib" EXCLUDE
    PATTERN "tkinter" EXCLUDE
    PATTERN "turtledemo" EXCLUDE
    PATTERN "*.a" EXCLUDE)
if(WIN32)
    set(_wolfi_python_tools "${WOLFI_DEPS_ROOT}/tools/python3")
    # Keep vcpkg's interpreter and its app-local DLLs together for standalone use.
    install(DIRECTORY "${_wolfi_python_tools}/"
        DESTINATION "${WOLFI_INSTALL_BIN_DIR}/python" ${_wolfi_stdlib_excludes}
        PATTERN "*.pdb" EXCLUDE
        PATTERN "_freeze_module.exe" EXCLUDE)
    # Extension modules using Python's stable ABI need python3.dll as well.
    file(GLOB _wolfi_python_stable_abi "${WOLFI_DEPS_ROOT}/bin/python3.dll")
    install(FILES ${_wolfi_python_stable_abi} ${_wolfi_crt_dlls}
        DESTINATION "${WOLFI_INSTALL_BIN_DIR}/python")
else()
    if(NOT IS_DIRECTORY "${WOLFI_DEPS_ROOT}/lib/python${_wolfi_python_version}")
        message(FATAL_ERROR "Deploy: Python standard library not found in ${WOLFI_DEPS_ROOT}/lib/python${_wolfi_python_version}")
    endif()
    install(DIRECTORY "${WOLFI_DEPS_ROOT}/lib/python${_wolfi_python_version}"
        DESTINATION "${WOLFI_INSTALL_BIN_DIR}/python/lib" ${_wolfi_stdlib_excludes})
    install(PROGRAMS "${WOLFI_DEPS_ROOT}/tools/python3/python${_wolfi_python_version}"
        DESTINATION "${WOLFI_INSTALL_BIN_DIR}/python/bin")
endif()
install(DIRECTORY "${WOLFI_DEPS_ROOT}/lib/python/pxr"
    DESTINATION "${WOLFI_INSTALL_BIN_DIR}/python/usd"
    PATTERN "__pycache__" EXCLUDE
    PATTERN "*.pdb" EXCLUDE)

# ---------------------------------------------------------------------------
# Editor resources
# ---------------------------------------------------------------------------
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shaders/"
    DESTINATION "${WOLFI_INSTALL_BIN_DIR}/shaders"
    FILES_MATCHING PATTERN "*.spv")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/"
    DESTINATION "${WOLFI_INSTALL_BIN_DIR}/assets")

# Third-party licenses: one copyright file per vcpkg port that went into the build.
file(GLOB WOLFI_DEP_COPYRIGHTS "${WOLFI_DEPS_ROOT}/share/*/copyright")
foreach(copyright_file IN LISTS WOLFI_DEP_COPYRIGHTS)
    get_filename_component(port_dir "${copyright_file}" DIRECTORY)
    get_filename_component(port_name "${port_dir}" NAME)
    install(FILES "${copyright_file}" DESTINATION "licenses" RENAME "${port_name}.txt")
endforeach()

if(UNIX AND NOT APPLE)
    set(WOLFI_DEPLOY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deploy/linux")
    set(WOLFI_DEPLOY_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/deploy")
    set(WOLFI_LAUNCHER_EXECUTABLE "${WOLFI_INSTALL_BIN_DIR}/${PROJECT_NAME}")
    configure_file("${WOLFI_DEPLOY_DIR}/launcher.sh.in"
        "${WOLFI_DEPLOY_GENERATED_DIR}/${PROJECT_NAME}.sh" @ONLY)
    configure_file("${WOLFI_DEPLOY_DIR}/application.desktop.in"
        "${WOLFI_DEPLOY_GENERATED_DIR}/${PROJECT_NAME}.desktop" @ONLY)
    # Launcher (sets HGI_ENABLE_VULKAN before USD loads). The desktop file's
    # Exec= names it, so CPack's generated AppImage AppRun runs it; tarball
    # users start it directly. Its name must differ from the executable's
    # because CPack resolves Exec= by bare file name.
    install(PROGRAMS "${WOLFI_DEPLOY_GENERATED_DIR}/${PROJECT_NAME}.sh" DESTINATION ".")
    # freedesktop locations; CPack's AppImage generator links both into the
    # AppDir root (they must not already be there).
    install(FILES "${WOLFI_DEPLOY_GENERATED_DIR}/${PROJECT_NAME}.desktop"
        DESTINATION "share/applications")
    # Named after the desktop file's Icon= entry.
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/app_icon.svg"
        DESTINATION "share/icons/hicolor/scalable/apps"
        RENAME "${PROJECT_NAME}.svg")
endif()

# ---------------------------------------------------------------------------
# Optional HdWolfi render plugin
# ---------------------------------------------------------------------------
set(WOLFI_PACKAGE_SUFFIX "")
set(WOLFI_HDWOLFI_VERSION_LINE "HdWolfi: not bundled")
if(WOLFI_WITH_HDWOLFI)
    include("${CMAKE_CURRENT_LIST_DIR}/HdWolfi.cmake")
    target_compile_definitions(wolfikano PRIVATE WOLFI_BUNDLED_RENDERER_PLUGIN="HdWolfiPlugin")
    set(WOLFI_PACKAGE_SUFFIX "-hdwolfi")
    set(WOLFI_HDWOLFI_VERSION_LINE "HdWolfi: ${WOLFI_HDWOLFI_RESOLVED_TAG} (https://github.com/whazabi/wolfkano)")
endif()

if(WIN32)
    # Scan the editor and its plugins for dependencies. The standalone Python
    # runtime already has app-local DLLs, which would conflict with copies in bin/.
    set(_wolfi_windows_deps [[
        set(_bin "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/@WOLFI_INSTALL_BIN_DIR@")
        set(_search_dirs "${_bin}")
        set(_hdwolfi_bin "@WOLFI_HDWOLFI_DEPS_BIN@")
        if(_hdwolfi_bin)
            list(APPEND _search_dirs "${_hdwolfi_bin}")
        endif()
        set(_pre_excludes [==[@WOLFI_SYSTEM_LIB_PRE_EXCLUDES@]==])
        set(_post_excludes [==[@WOLFI_SYSTEM_LIB_POST_EXCLUDES@]==])
        file(GLOB _libraries "${_bin}/*.dll")
        file(GLOB_RECURSE _plugin_libraries "${_bin}/usd/*.dll" "${_bin}/plugins/*.dll")
        file(GET_RUNTIME_DEPENDENCIES
            EXECUTABLES "${_bin}/@PROJECT_NAME@.exe"
            LIBRARIES ${_libraries} ${_plugin_libraries}
            DIRECTORIES ${_search_dirs}
            PRE_EXCLUDE_REGEXES ${_pre_excludes}
            POST_EXCLUDE_REGEXES ${_post_excludes}
            RESOLVED_DEPENDENCIES_VAR _resolved
        )
        foreach(_dependency IN LISTS _resolved)
            cmake_path(IS_PREFIX _bin "${_dependency}" NORMALIZE _already_staged)
            if(NOT _already_staged)
                file(INSTALL "${_dependency}" DESTINATION "${_bin}")
            endif()
        endforeach()
    ]])
    string(CONFIGURE "${_wolfi_windows_deps}" _wolfi_windows_deps @ONLY)
    install(CODE "${_wolfi_windows_deps}")
endif()

# ---------------------------------------------------------------------------
# VERSIONS.txt
# ---------------------------------------------------------------------------
find_package(Git QUIET)
set(WOLFI_GIT_DESCRIBE "unknown")
if(GIT_EXECUTABLE)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" describe --always --dirty --tags
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE WOLFI_GIT_DESCRIBE
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/VERSIONS.txt"
    "${PROJECT_NAME}: ${PROJECT_VERSION} (${WOLFI_GIT_DESCRIBE})\n"
    "OpenUSD: ${PXR_VERSION}\n"
    "${WOLFI_HDWOLFI_VERSION_LINE}\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/VERSIONS.txt" DESTINATION ".")

# ---------------------------------------------------------------------------
# Strip every ELF in the install tree. CPACK_STRIP_FILES only strips
# install(TARGETS) outputs; the vcpkg/USD/plugin libraries arrive unstripped.
# Must stay the last install() rule in the project.
# ---------------------------------------------------------------------------
if(UNIX AND NOT APPLE AND CMAKE_STRIP)
    find_program(WOLFI_PATCHELF_EXECUTABLE patchelf REQUIRED)
    set(WOLFI_STRIP_INSTALL_CODE [[
        set(_root "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/bin")
        file(GLOB_RECURSE _candidates LIST_DIRECTORIES false "${_root}/*")
        foreach(_file IN LISTS _candidates)
            if(IS_SYMLINK "${_file}")
                continue()
            endif()
            file(READ "${_file}" _magic LIMIT 4 HEX)
            if(_magic STREQUAL "7f454c46")
                # USD plugin modules (bin/usd/...) and Python extension
                # modules (bin/python/...) carry vcpkg's $ORIGIN/../../lib,
                # which points nowhere in this flat layout. Point them back at
                # bin/, where every shared library lives.
                file(RELATIVE_PATH _rel "${_root}" "${_file}")
                if(_rel MATCHES "^(usd|python)/")
                    get_filename_component(_dir "${_file}" DIRECTORY)
                    file(RELATIVE_PATH _up "${_dir}" "${_root}")
                    execute_process(
                        COMMAND "@WOLFI_PATCHELF_EXECUTABLE@" --set-rpath "$ORIGIN:$ORIGIN/${_up}" "${_file}"
                        RESULT_VARIABLE _patch_result)
                    if(NOT _patch_result EQUAL 0)
                        message(FATAL_ERROR "patchelf failed for ${_file}")
                    endif()
                endif()
                execute_process(COMMAND "@CMAKE_STRIP@" --strip-unneeded "${_file}"
                    RESULT_VARIABLE _strip_result)
                if(NOT _strip_result EQUAL 0)
                    message(WARNING "strip failed for ${_file}")
                endif()
            endif()
        endforeach()
    ]])
    string(CONFIGURE "${WOLFI_STRIP_INSTALL_CODE}" WOLFI_STRIP_INSTALL_CODE @ONLY)
    install(CODE "${WOLFI_STRIP_INSTALL_CODE}")
endif()

# ---------------------------------------------------------------------------
# CPack
# ---------------------------------------------------------------------------
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    set(WOLFI_PACKAGE_ARCH "x86_64")
else()
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" WOLFI_PACKAGE_ARCH)
endif()
string(TOLOWER "${CMAKE_SYSTEM_NAME}" WOLFI_PACKAGE_OS)

set(CPACK_PACKAGE_NAME "${PROJECT_NAME}")
set(CPACK_PACKAGE_VENDOR "whazabi")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Vulkan-based USD scene editor")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME
    "${PROJECT_NAME}-${PROJECT_VERSION}-${WOLFI_PACKAGE_OS}-${WOLFI_PACKAGE_ARCH}${WOLFI_PACKAGE_SUFFIX}")
file(CONFIGURE OUTPUT portable-package-name.txt CONTENT "@CPACK_PACKAGE_FILE_NAME@\n" @ONLY)
# Archives get a top-level folder; the AppImage generator needs it OFF (the
# install tree is the AppDir and appimagetool writes the result to ../).
# Set per generator because one CPackConfig serves both.
set(CPACK_PROJECT_CONFIG_FILE "${CMAKE_CURRENT_LIST_DIR}/CPackProjectConfig.cmake")
set(CPACK_ARCHIVE_THREADS 0)
set(CPACK_THREADS 0)

if(WIN32)
    set(CPACK_GENERATOR "ZIP")
    # Windows version resources require four numeric components.
    set(WOLFI_WINDOWS_VERSION "${PROJECT_VERSION_MAJOR}")
    foreach(component IN ITEMS MINOR PATCH TWEAK)
        if(PROJECT_VERSION_${component} STREQUAL "")
            string(APPEND WOLFI_WINDOWS_VERSION ".0")
        else()
            string(APPEND WOLFI_WINDOWS_VERSION ".${PROJECT_VERSION_${component}}")
        endif()
    endforeach()
    configure_file(deploy/windows/portable.nsi.in portable.nsi @ONLY)
else()
    set(CPACK_GENERATOR "AppImage")

    # AppImage looks up the icon by filename, including its extension.
    set(CPACK_PACKAGE_ICON "${PROJECT_NAME}.svg")
    set(CPACK_APPIMAGE_DESKTOP_FILE "${PROJECT_NAME}.desktop")
    set(CPACK_APPIMAGE_NO_APPSTREAM ON)
    # zstd at max level with 1 MiB blocks: near-xz size, much faster startup.
    set(CPACK_APPIMAGE_MKSQUASHFS_OPTIONS "-Xcompression-level;19;-b;1048576")
    # Pinned static type2 runtime (no libfuse2 dependency, no download at package time).
    set(WOLFI_APPIMAGE_RUNTIME_FILE "$ENV{APPIMAGE_RUNTIME_FILE}" CACHE FILEPATH
        "AppImage type2 runtime embedded into the AppImage (empty = let appimagetool download one)")
    if(WOLFI_APPIMAGE_RUNTIME_FILE)
        set(CPACK_APPIMAGE_RUNTIME_FILE "${WOLFI_APPIMAGE_RUNTIME_FILE}")
    endif()
endif()

include(CPack)
