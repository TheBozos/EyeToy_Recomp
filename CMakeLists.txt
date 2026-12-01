cmake_minimum_required(VERSION 3.21)
project(EyeToy_Recomp LANGUAGES CXX)

# EyeToy: Play (NTSC-U, SCUS-97319) on BozoEngine: the game's EE code recompiled by bozo-recomp, every library and kernel
# call answered natively by the engine's runtime. No PS2 hardware model.
# The ELF comes from the player's own disc (scripts/extract_iso.sh puts it in game/).
#
# A SKELETON: it imports the engine and checks the ELF. The rest (the prepared image, the externals list, bozo-recomp's
# translation, the port's runtime and the executables eyetoy-headless and eyetoy) is this port's own work: copy
# it from a finished port (Onimusha_Recomp, Shinobido_WOTN_Recomp or Amplitude_Recomp) and rename.

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

set(EYETOY_GAME_DIR "${CMAKE_SOURCE_DIR}/game" CACHE PATH "User-owned extracted disc files")
set(BOZO_ENGINE_DIR "${CMAKE_SOURCE_DIR}/BozoEngine" CACHE PATH "Pinned native engine source")
option(EYETOY_WINDOW "Build the SDL3 native game window (eyetoy) next to eyetoy-headless" ON)
set(BOZO_APP ${EYETOY_WINDOW} CACHE BOOL "" FORCE)
set(BOZO_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
add_subdirectory("${BOZO_ENGINE_DIR}" BozoEngine)

set(eyetoy_elf ${EYETOY_GAME_DIR}/SCUS_973.19)
if(NOT EXISTS ${eyetoy_elf})
  message(FATAL_ERROR "${eyetoy_elf} not found: run scripts/extract_iso.sh <iso> first")
endif()
