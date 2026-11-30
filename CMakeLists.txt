cmake_minimum_required(VERSION 3.18)
project(pieinthesky CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -mcpu=cortex-a53")

find_package(PkgConfig REQUIRED)
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET pangocairo cairo libcurl libdrm libavformat libavcodec libswscale libavutil)
find_package(nlohmann_json REQUIRED)
find_package(Threads REQUIRED)

add_executable(pieinthesky
  src/main.cpp
  src/display.cpp
  src/clips.cpp
  src/compositor.cpp
  src/ui.cpp
  src/data.cpp)
target_compile_options(pieinthesky PRIVATE -Wall -Wextra)
target_link_libraries(pieinthesky PRIVATE PkgConfig::DEPS nlohmann_json::nlohmann_json Threads::Threads)
