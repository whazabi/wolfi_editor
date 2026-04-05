cmake_minimum_required(VERSION 3.24)

project(wolfi-editor VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Vulkan REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(pxr REQUIRED)

add_executable(wolfi-editor
    src/main.cpp
    src/app/EditorApplication.cpp
    src/app/EditorApplication.h
)

target_compile_definitions(wolfi-editor PRIVATE
    NOMINMAX
)

target_link_libraries(wolfi-gui PRIVATE
    Vulkan::Vulkan
    glfw
    glm::glm
)

target_include_directories(wolfi-gui PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    ${Stb_INCLUDE_DIR}
)

set_target_properties(wolfi-gui PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
