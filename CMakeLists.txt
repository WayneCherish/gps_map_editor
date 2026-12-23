cmake_minimum_required(VERSION 3.16)
project(gps_map_editor VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(GME_LOCAL_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.deps/root/usr")
if(EXISTS "${GME_LOCAL_ROOT}")
  list(PREPEND CMAKE_PREFIX_PATH "${GME_LOCAL_ROOT}")
  list(PREPEND CMAKE_LIBRARY_PATH "${GME_LOCAL_ROOT}/lib/x86_64-linux-gnu")
  list(PREPEND CMAKE_INCLUDE_PATH "${GME_LOCAL_ROOT}/include")
  set(CMAKE_BUILD_RPATH "${GME_LOCAL_ROOT}/lib/x86_64-linux-gnu")
endif()

find_package(Threads REQUIRED)
find_package(OpenGL REQUIRED)
find_package(GLEW REQUIRED)
find_package(glfw3 REQUIRED)
find_package(CURL REQUIRED)
find_package(pugixml REQUIRED)
find_package(nlohmann_json REQUIRED)
find_path(STB_INCLUDE_DIR NAMES stb/stb_image.h REQUIRED)

add_library(gme_core
  src/core/align.cpp
  src/core/geo.cpp
  src/core/geometry.cpp
  src/core/guidance.cpp
  src/core/compare_mode.cpp
  src/io/csv_io.cpp
  src/io/geojson_io.cpp
  src/io/osm_io.cpp
  src/io/yaml_io.cpp
  src/io/io_internal.cpp
  src/io/document_io.cpp
  src/io/hil_client.cpp
)
target_include_directories(gme_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${STB_INCLUDE_DIR}"
)

# HiL consistency-compare mode reuses the single-sourced transport/protocol
# from the sibling local-rtk/hil_transport package (no copy-drift). When the
# package is absent the compare mode is compiled out and the editor behaves
# exactly as before.
set(HIL_TRANSPORT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../local-rtk/hil_transport")
if(EXISTS "${HIL_TRANSPORT_ROOT}/include/hil_transport/transport.hpp")
  message(STATUS "HiL compare mode: using hil_transport at ${HIL_TRANSPORT_ROOT}")
  target_include_directories(gme_core PUBLIC "${HIL_TRANSPORT_ROOT}/include")
  target_compile_definitions(gme_core PUBLIC GME_ENABLE_COMPARE_MODE=1)
  # Compile the transport source directly so we do not depend on a prebuilt
  # .a that may target a different toolchain.
  target_sources(gme_core PRIVATE "${HIL_TRANSPORT_ROOT}/src/udp_transport.cpp")
else()
  message(WARNING "HiL compare mode: hil_transport not found; compare mode disabled")
endif()

target_link_libraries(gme_core PUBLIC
  pugixml::pugixml
  nlohmann_json::nlohmann_json
)
target_compile_options(gme_core PRIVATE -Wall -Wextra -Wpedantic)

add_library(gme_render
  src/render/camera.cpp
  src/render/renderer.cpp
  src/render/tile_manager.cpp
  src/render/text_renderer.cpp
)
target_include_directories(gme_render PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${STB_INCLUDE_DIR}"
)
target_compile_definitions(gme_render PUBLIC GLEW_NO_GLU)
target_link_libraries(gme_render PUBLIC
  gme_core
  Threads::Threads
  OpenGL::GL
  GLEW::GLEW
  glfw
  CURL::libcurl
)
target_compile_options(gme_render PRIVATE -Wall -Wextra -Wpedantic)

add_executable(gps_map_editor
  src/app/main.cpp
  src/app/application.cpp
)
target_link_libraries(gps_map_editor PRIVATE gme_core gme_render)
target_compile_options(gps_map_editor PRIVATE -Wall -Wextra -Wpedantic)

enable_testing()
add_executable(gme_core_tests tests/core_tests.cpp)
target_link_libraries(gme_core_tests PRIVATE gme_core)
target_compile_options(gme_core_tests PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME gme_core_tests COMMAND gme_core_tests)

# Headless HiL comparison harness: links gme_core (real HilClient /
# MapRequestServer / CompareMode / hdmap loader) so the production code path is
# exercised without the OpenGL window. Used for Docker<->Orin consistency runs.
if(EXISTS "${HIL_TRANSPORT_ROOT}/include/hil_transport/transport.hpp")
  add_executable(hil_compare_hub tools/hil_compare_hub.cpp)
  target_link_libraries(hil_compare_hub PRIVATE gme_core Threads::Threads)
  target_compile_options(hil_compare_hub PRIVATE -Wall -Wextra)
endif()
