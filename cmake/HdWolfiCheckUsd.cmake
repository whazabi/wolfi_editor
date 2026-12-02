# cmake -DEDITOR_STATUS=<file> -DPLUGIN_STATUS=<file> -P HdWolfiCheckUsd.cmake
#
# Compares the core "usd" package record in two vcpkg status databases.
# Version/port-version mismatch -> error (plugin would crash in the editor).
# ABI hash mismatch only -> warning (same sources, different build inputs).

function(_read_usd_record status_file out_version out_abi)
    if(NOT EXISTS "${status_file}")
        message(FATAL_ERROR "vcpkg status file not found: ${status_file}")
    endif()
    file(READ "${status_file}" status)
    # Records are separated by blank lines; the core record has no Feature: line.
    string(REPLACE "\n\n" ";" records "${status}")
    foreach(record IN LISTS records)
        if(record MATCHES "(^|\n)Package: usd\n" AND NOT record MATCHES "\nFeature: ")
            string(REGEX MATCH "\nVersion: ([^\n]+)" _ "${record}")
            set(version "${CMAKE_MATCH_1}")
            set(port_version "0")
            if(record MATCHES "\nPort-Version: ([^\n]+)")
                set(port_version "${CMAKE_MATCH_1}")
            endif()
            string(REGEX MATCH "\nAbi: ([^\n]+)" _ "${record}")
            set(${out_version} "${version}#${port_version}" PARENT_SCOPE)
            set(${out_abi} "${CMAKE_MATCH_1}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
    message(FATAL_ERROR "No installed 'usd' package recorded in ${status_file}")
endfunction()

_read_usd_record("${EDITOR_STATUS}" editor_version editor_abi)
_read_usd_record("${PLUGIN_STATUS}" plugin_version plugin_abi)

if(NOT editor_version STREQUAL plugin_version)
    message(FATAL_ERROR "HdWolfi was built against OpenUSD ${plugin_version}, "
        "but the editor ships ${editor_version}. Align the vcpkg baselines.")
endif()
if(NOT editor_abi STREQUAL plugin_abi)
    message(WARNING "HdWolfi: OpenUSD ${editor_version} matches, but the vcpkg ABI hash differs "
        "(editor ${editor_abi}, plugin ${plugin_abi}). Shipping the editor's USD build.")
else()
    message(STATUS "HdWolfi: OpenUSD ${editor_version} ABI hash matches the editor")
endif()
