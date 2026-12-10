cmake_minimum_required(VERSION 3.26)
# Checks for the streaming viewport (README.md). Not part of the editor build.

# headless_render needs OpenUSD, quic_check does not. Linux only, like the server.
option(CHECK_HEADLESS "Build headless_render" OFF)
if(CHECK_HEADLESS)
    list(APPEND VCPKG_MANIFEST_FEATURES headless)
endif()

project(WolfiStreamingChecks LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)
find_package(msquic CONFIG REQUIRED)

add_executable(quic_check quic_check.cpp)
target_link_libraries(quic_check PRIVATE msquic Threads::Threads)
# The folder with the program gets copied to other machines, so keep msquic next
# to it. On Windows vcpkg already copies the DLL.
if(UNIX)
    set_target_properties(quic_check PROPERTIES BUILD_RPATH "$ORIGIN" BUILD_RPATH_USE_ORIGIN ON SKIP_BUILD_RPATH OFF)
    add_custom_command(TARGET quic_check POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:msquic>" "$<TARGET_FILE_DIR:quic_check>/$<TARGET_SONAME_FILE_NAME:msquic>"
        VERBATIM)
endif()
if(WIN32)
    target_compile_definitions(quic_check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

if(CHECK_HEADLESS)
    set(EDITOR_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../src")
    # As in the editor's CMakeLists.txt: pxr must find vcpkg's Python.
    if(NOT DEFINED Python3_EXECUTABLE)
        set(Python3_EXECUTABLE "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/python3/python3")
    endif()
    find_package(Vulkan REQUIRED)
    find_package(pxr REQUIRED)

    add_executable(headless_render
        headless_render.cpp
        headless_vulkan.cpp
        "${EDITOR_SOURCE_DIR}/render/hydra/HydraEngine.cpp")
    target_include_directories(headless_render PRIVATE "${EDITOR_SOURCE_DIR}")
    target_compile_definitions(headless_render PRIVATE WOLFIHYDRA_EXPORTS)
    # OpenUSD's libraries take the Python symbols (see the editor's
    # CMakeLists.txt) and those of headless_vulkan.cpp from the executable.
    target_link_libraries(Python3::Python INTERFACE util)
    target_link_options(headless_render PRIVATE "LINKER:--as-needed")
    target_link_libraries(headless_render PRIVATE
        hd hdx hgiVulkan usdImaging Vulkan::Vulkan ${PXR_LIBRARIES} ${CMAKE_DL_LIBS}
        "$<LINK_LIBRARY:WHOLE_ARCHIVE,Python3::Python>")
    # It runs from the bin/ folder of an editor package (make-package.sh).
    set_target_properties(headless_render PROPERTIES
        ENABLE_EXPORTS ON BUILD_RPATH "$ORIGIN" BUILD_RPATH_USE_ORIGIN ON)
endif()
