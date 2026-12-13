cmake_minimum_required(VERSION 3.20)
project(threebody LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

include(FetchContent)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
if(EMSCRIPTEN)
  set(PLATFORM Web CACHE STRING "" FORCE)  # raylib für WebGL bauen
endif()
FetchContent_Declare(
  raylib
  GIT_REPOSITORY https://github.com/raysan5/raylib.git
  GIT_TAG 5.5
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(raylib)

# Physik als eigene Bibliothek ohne Grafik-Abhängigkeit
add_library(sim STATIC src/sim.cpp)
target_include_directories(sim PUBLIC src)

# Schriften (Source Sans 3, SIL Open Font License) direkt ins Programm einbetten
include(cmake/EmbedFile.cmake)
embed_file(${CMAKE_SOURCE_DIR}/assets/fonts/SourceSans3-Regular.ttf  kFontRegular  ${CMAKE_BINARY_DIR}/gen/font_regular.cpp)
embed_file(${CMAKE_SOURCE_DIR}/assets/fonts/SourceSans3-Semibold.ttf kFontSemibold ${CMAKE_BINARY_DIR}/gen/font_semibold.cpp)

add_executable(threebody src/main.cpp ${CMAKE_BINARY_DIR}/gen/font_regular.cpp ${CMAKE_BINARY_DIR}/gen/font_semibold.cpp)
target_link_libraries(threebody PRIVATE sim raylib)

if(EMSCRIPTEN)
  # Ergebnis: index.html + index.js + index.wasm, direkt als statische Seite auslieferbar
  set_target_properties(threebody PROPERTIES OUTPUT_NAME index SUFFIX ".html")
  target_link_options(threebody PRIVATE
    -sUSE_GLFW=3
    -sALLOW_MEMORY_GROWTH=1
    -sGL_ENABLE_GET_PROC_ADDRESS=1
    --shell-file ${CMAKE_SOURCE_DIR}/web/shell.html)
  set_property(TARGET threebody APPEND PROPERTY LINK_DEPENDS ${CMAKE_SOURCE_DIR}/web/shell.html)
else()
  # GLFW-Header für den Klick-Callback (raylib bringt GLFW mit)
  target_include_directories(threebody PRIVATE ${raylib_SOURCE_DIR}/src/external/glfw/include)
  if(APPLE)
    target_link_libraries(threebody PRIVATE "-framework IOKit" "-framework Cocoa" "-framework OpenGL")
  endif()

  # Headless-Plausibilitätstest der Physik
  add_executable(sim_check tools/sim_check.cpp)
  target_link_libraries(sim_check PRIVATE sim)
endif()

if(MSVC)
  target_compile_options(threebody PRIVATE /W3)
else()
  target_compile_options(sim PRIVATE -Wall -Wextra)
  target_compile_options(threebody PRIVATE -Wall -Wextra)
endif()
