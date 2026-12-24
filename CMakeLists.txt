# Windows build of All-Pro Football 2K8 Recomp.

cmake_minimum_required(VERSION 3.25)
project(apf2k8 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(APF_ENABLE_FRANCHISE "Include optional Franchise mode hook (requires APF_FRANCHISE=1 at runtime)" OFF)
option(APF_ENABLE_SMART_QB "Include optional CPU quarterback read progression hook" OFF)

find_package(rexglue 0.13.1 REQUIRED CONFIG)
rexglue_project(apf2k8 OUTPUT_DIR generated/default)

set(APF_SOURCES
  src/main.cpp
  src/game_fixes.cpp
  src/mods.cpp
  src/helmet_logos.cpp
)

if(APF_ENABLE_FRANCHISE)
  list(APPEND APF_SOURCES src/franchise_test.cpp)
endif()

if(APF_ENABLE_SMART_QB)
  list(APPEND APF_SOURCES src/quarterback.cpp)
endif()

if(WIN32)
  list(APPEND APF_SOURCES resources/apf2k8.rc)
endif()

add_executable(apf2k8 ${APF_SOURCES})
rexglue_setup_target(apf2k8)
