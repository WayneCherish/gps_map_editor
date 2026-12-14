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
  src/io/csv_io.cpp
  src/io/geojson_io.cpp
  src/io/osm_io.cpp
  src/io/yaml_io.cpp
  src/io/io_internal.cpp
  src/io/document_io.cpp
)
target_include_directories(gme_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${STB_INCLUDE_DIR}"
)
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
