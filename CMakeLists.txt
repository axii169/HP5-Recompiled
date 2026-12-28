# hp5 - ReXGlue Recompiled Project
#
# The SDK package provides rexglue_project and the rexglue_setup_* functions.

cmake_minimum_required(VERSION 3.25)
project(hp5 VERSION 0.7.2 LANGUAGES CXX)

set(HP5_GAME_NAME "Harry Potter and the Order of the Phoenix")
set(HP5_DISPLAY_VERSION "${PROJECT_VERSION} beta")
set(HP5_VERSION_PATCH 0)
if (NOT "${PROJECT_VERSION_PATCH}" STREQUAL "")
  set(HP5_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
endif ()
configure_file(src/version.h.in version.h @ONLY)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  find_package(rexglue 0.13.1 REQUIRED CONFIG)
endif ()
rexglue_project(hp5 OUTPUT_DIR generated/default)

# Host sources. src/main.cpp stays on the executable.
set(HP5_HOST_SOURCES src/hp5_hooks.cpp src/hp5_options.cpp src/hp5_pause.cpp src/hp5_framerate.cpp
    src/hp5_achievements.cpp src/hp5_input.cpp src/hp5_prompts.cpp src/hp5_recomp.cpp)

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(hp5_common OBJECT ${HP5_HOST_SOURCES})
rexglue_setup_host_library(hp5_common)

option(HP5_PORTABLE "Build from the player's Xbox disc only" OFF)
if (WIN32)
  enable_language(RC)
  if (HP5_PORTABLE)
    target_compile_definitions(hp5_common PUBLIC HP5_PORTABLE)
  else ()
    set(HP5_ICON_FILE "hp5.ico")
    set(HP5_ACHIEVEMENT_WAVE "achievement-unlocked.wav")
    configure_file(resources/hp5.ico hp5.ico COPYONLY)
    configure_file(resources/achievement-unlocked.wav achievement-unlocked.wav COPYONLY)
    configure_file(resources/texts.bin texts.bin COPYONLY)
    set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/hp5.rc"
      APPEND PROPERTY OBJECT_DEPENDS "${HP5_ICON_FILE}" "${HP5_ACHIEVEMENT_WAVE}" "texts.bin")
  endif ()
  configure_file(resources/hp5.rc.in hp5.rc @ONLY)
  add_executable(hp5 WIN32 src/main.cpp src/menus.cpp "${CMAKE_CURRENT_BINARY_DIR}/hp5.rc")
  set_target_properties(hp5 PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/out/hp5-debug"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}"
    PDB_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/out/symbols/Release"
    PDB_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/out/symbols/Debug")
else ()
  add_executable(hp5 src/main.cpp src/menus.cpp)
endif ()

rexglue_setup_target(hp5 NO_COPY)
# Reuse the SDK's PNG decoder for the Xbox 360 achievement icons.
set(HP5_REXGLUE_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/local/rexglue-source")
if (REXSDK_DIR)
  set(HP5_REXGLUE_SOURCE "${REXSDK_DIR}")
endif ()
target_sources(hp5 PRIVATE "${HP5_REXGLUE_SOURCE}/src/ui/overlay/image_decode.cpp")
target_include_directories(hp5 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
    "${HP5_REXGLUE_SOURCE}/src" "${HP5_REXGLUE_SOURCE}/thirdparty/stb")
target_link_libraries(hp5 PRIVATE hp5_common)

if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/RecompAchievements/sdk/CMakeLists.txt")
  enable_language(C)
  if (WIN32 AND NOT CMAKE_AR)
    # The compact Clang kit includes llvm-lib, not llvm-ar.
    find_program(HP5_LIB NAMES llvm-lib REQUIRED)
    set(CMAKE_C_CREATE_STATIC_LIBRARY "\"${HP5_LIB}\" /nologo /out:<TARGET> <OBJECTS>")
  endif ()
  add_subdirectory(third_party/RecompAchievements/sdk EXCLUDE_FROM_ALL)
  target_link_libraries(hp5_common PUBLIC rl_achievements)
  target_compile_definitions(hp5_common PUBLIC HP5_RECOMP_ACHIEVEMENTS)
elseif (HP5_PORTABLE)
  message(FATAL_ERROR "The portable build needs RecompAchievements")
endif ()



