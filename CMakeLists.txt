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

add_executable(threebody src/main.cpp)
target_link_libraries(threebody PRIVATE sim raylib)
if(APPLE)
  target_link_libraries(threebody PRIVATE "-framework IOKit" "-framework Cocoa" "-framework OpenGL")
endif()

# Headless-Plausibilitätstest der Physik
add_executable(sim_check tools/sim_check.cpp)
target_link_libraries(sim_check PRIVATE sim)

if(MSVC)
  target_compile_options(threebody PRIVATE /W3)
else()
  target_compile_options(sim PRIVATE -Wall -Wextra)
  target_compile_options(threebody PRIVATE -Wall -Wextra)
endif()
