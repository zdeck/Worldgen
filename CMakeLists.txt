cmake_minimum_required(VERSION 3.25)

project(Worldgen VERSION 0.17.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
    add_compile_options(/utf-8 /bigobj)
endif()

# Keep Crease as an external sibling checkout. Worldgen remains a separate repo.
set(CREASE_SOURCE_DIR "" CACHE PATH "Path to the Crease source checkout")
if(NOT CREASE_SOURCE_DIR)
    message(FATAL_ERROR "Set CREASE_SOURCE_DIR to your local Crease checkout, e.g. C:/dev/Crease")
endif()
if(NOT EXISTS "${CREASE_SOURCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "CREASE_SOURCE_DIR does not contain Crease's CMakeLists.txt: ${CREASE_SOURCE_DIR}")
endif()

set(CREASE_BUILD_SANDBOX OFF CACHE BOOL "" FORCE)
set(CREASE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CREASE_PROFILING OFF CACHE BOOL "" FORCE)
add_subdirectory("${CREASE_SOURCE_DIR}" crease)

add_executable(worldgen src/main.cpp)
target_link_libraries(worldgen PRIVATE crease::crease)
target_compile_definitions(worldgen PRIVATE WORLDGEN_CREASE_ASSET_DIR="${CREASE_SOURCE_DIR}/assets")

if(COMMAND crease_set_warnings)
    crease_set_warnings(worldgen)
endif()

# Keep the executable in the same bin/<configuration> layout as Crease apps.
# Visual Studio is a multi-config generator, so include $<CONFIG> explicitly.
set_target_properties(worldgen PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
    FOLDER "apps"
    VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:worldgen>"
)
