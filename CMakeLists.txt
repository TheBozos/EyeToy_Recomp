cmake_minimum_required(VERSION 3.21)
project(EyeToy_Recomp LANGUAGES CXX)

# EyeToy: Play (NTSC-U, SCUS-97319) on BozoEngine: the game's EE code recompiled by bozo-recomp, every library and kernel
# call answered natively by the engine's runtime. No PS2 hardware model.
# The ELF comes from the player's own disc (scripts/extract_iso.sh puts it in game/). Laid out as Amplitude_Recomp's.

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

set(EYETOY_GAME_DIR "${CMAKE_SOURCE_DIR}/game" CACHE PATH "User-owned extracted disc files")
set(EYETOY_ISO "${CMAKE_SOURCE_DIR}/EyeToy - Play (USA).iso" CACHE FILEPATH "User-owned NTSC-U disc image")
# BozoEngine: the release cmake/bozo_engine.json pins, fetched into BozoEngine/ (cmake/bozo_engine_fetch.cmake), unless
# BOZO_ENGINE_DIR names another tree (development: a BozoEngine checkout).
set(BOZO_ENGINE_DIR "" CACHE PATH "BozoEngine's source tree (default: the release cmake/bozo_engine.json pins, in BozoEngine/)")
if(NOT BOZO_ENGINE_DIR OR BOZO_ENGINE_DIR STREQUAL "${CMAKE_SOURCE_DIR}/BozoEngine")
  include("${CMAKE_SOURCE_DIR}/cmake/bozo_engine_fetch.cmake")
  set(BOZO_ENGINE_DIR "${bozo_engine_tree}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/cmake/bozo_engine.json")
endif()
# The window build (eyetoy) comes once the game boots headless: off until then (no SDL3/ImGui fetch).
option(EYETOY_WINDOW "Build the SDL3 native game window (eyetoy) next to eyetoy-headless" ON)
set(BOZO_APP ${EYETOY_WINDOW} CACHE BOOL "" FORCE)
set(BOZO_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BOZO_REQUIRE_FFMPEG OFF CACHE BOOL "The movies need native decoding (not wired up yet)")
# The release's build (tools/eyetoy_build.py, with the build kit): the kit's minimal static FFmpeg (MPEG-2 video only)
# handed to BozoEngine as BOZO_FFMPEG_ROOT, and the game linked static with no console window. Without it (a developer's
# build): the system's FFmpeg through pkg-config.
set(EYETOY_FFMPEG_ROOT "" CACHE PATH "Minimal static FFmpeg folder (include/, lib/): the build kit's ffmpeg/")
if(EYETOY_FFMPEG_ROOT AND EXISTS "${EYETOY_FFMPEG_ROOT}/lib/libavcodec.a")
  set(BOZO_FFMPEG_ROOT "${EYETOY_FFMPEG_ROOT}" CACHE PATH "FFmpeg folder (include/, lib/) for libmpeg's decoder" FORCE)
  message(STATUS "EyeToy: the movies' FFmpeg from ${EYETOY_FFMPEG_ROOT} (static, MPEG-2 only)")
endif()
option(EYETOY_GUI_SUBSYSTEM "eyetoy.exe without a console window, linked static (the release's build: tools/eyetoy_build.py)" OFF)
add_subdirectory("${BOZO_ENGINE_DIR}" BozoEngine)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(eyetoy_elf ${EYETOY_GAME_DIR}/SCUS_973.19)
if(NOT EXISTS ${eyetoy_elf})
  message(FATAL_ERROR "${eyetoy_elf} not found: run scripts/extract_iso.sh <iso> first")
endif()
# eyetoy_prep: the lists made before translation; eyetoy_gen: bozo-recomp's output only (it removes any other eyetoy_*
# file there).
set(eyetoy_prep ${CMAKE_BINARY_DIR}/eyetoy_prep)
set(eyetoy_gen ${CMAKE_BINARY_DIR}/eyetoy_gen)
file(MAKE_DIRECTORY ${eyetoy_prep} ${eyetoy_gen})
file(GLOB eyetoy_port_sources CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/runtime/eyetoy_*.cpp)

# The executable with its single section split into code, VU microcode and data (tools/eyetoy_prepare.py): the image
# bozo-recomp translates and the runner loads. Its own symbols name every function: no symbol map.
set(eyetoy_image ${eyetoy_prep}/eyetoy.elf)
add_custom_command(OUTPUT ${eyetoy_image}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/eyetoy_prepare.py ${eyetoy_elf} ${eyetoy_image}
  DEPENDS ${eyetoy_elf} ${CMAKE_SOURCE_DIR}/tools/eyetoy_prepare.py
  COMMENT "Preparing SCUS_973.19")

# The externals list: library and kernel functions the engine answers become stubs; every address the port registers
# (tools/eyetoy_overrides_list.py scans runtime/) becomes an override or a native site.
set(eyetoy_externals ${eyetoy_prep}/eyetoy_externals.txt)
add_custom_command(OUTPUT ${eyetoy_externals}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/eyetoy_overrides_list.py ${CMAKE_SOURCE_DIR}/runtime ${eyetoy_prep}/eyetoy_overrides.txt
  COMMAND bozo-externals ${eyetoy_image} ${eyetoy_externals} --overrides ${eyetoy_prep}/eyetoy_overrides.txt
  DEPENDS bozo-externals ${eyetoy_image} ${CMAKE_SOURCE_DIR}/tools/eyetoy_overrides_list.py ${eyetoy_port_sources}
  COMMENT "Listing the externals of SCUS_973.19")

set(eyetoy_chunks 32)
set(eyetoy_sources ${eyetoy_gen}/eyetoy_functions.h ${eyetoy_gen}/eyetoy_table.cpp)
math(EXPR eyetoy_last "${eyetoy_chunks} - 1")
foreach(i RANGE ${eyetoy_last})
  if(i LESS 10)
    list(APPEND eyetoy_sources ${eyetoy_gen}/eyetoy_00${i}.cpp)
  else()
    list(APPEND eyetoy_sources ${eyetoy_gen}/eyetoy_0${i}.cpp)
  endif()
endforeach()
add_custom_command(OUTPUT ${eyetoy_sources}
  COMMAND bozo-recomp ${eyetoy_image} ${eyetoy_gen} --prefix eyetoy --files ${eyetoy_chunks} --no-comments
          --externals ${eyetoy_externals} --report ${eyetoy_prep}/eyetoy_report.txt
  DEPENDS bozo-recomp ${eyetoy_image} ${eyetoy_externals}
  COMMENT "Recompiling SCUS_973.19")
add_custom_target(eyetoy_generate DEPENDS ${eyetoy_sources})

add_library(eyetoy_game STATIC ${eyetoy_sources})
target_link_libraries(eyetoy_game PUBLIC bozo_runtime_headers)
target_include_directories(eyetoy_game PUBLIC ${eyetoy_gen})
target_compile_options(eyetoy_game PRIVATE -O1 -w -ffp-contract=off)

# The IOP modules, statically compiled from the player's disc (tools/eyetoy_bozo_audio.py, docs/native-irx.md in
# BozoEngine): Sony's LIBSD and SDRDRV, and MSTR61D (the game's sound and streaming driver).
set(eyetoy_audio_gen ${CMAKE_BINARY_DIR}/eyetoy_audio_gen)
set(eyetoy_audio_names LIBSD SDRDRV MSTR61D)
set(eyetoy_audio_outputs ${eyetoy_audio_gen}/eyetoy_audio_modules.h)
set(eyetoy_audio_inputs)
set(eyetoy_audio_code)
foreach(module ${eyetoy_audio_names})
  string(TOLOWER "${module}" lower)
  list(APPEND eyetoy_audio_outputs ${eyetoy_audio_gen}/${lower}_iop.cpp)
  list(APPEND eyetoy_audio_code ${eyetoy_audio_gen}/${lower}_iop.cpp)
  list(APPEND eyetoy_audio_inputs ${EYETOY_GAME_DIR}/MODULES/${module}.IRX)
endforeach()
add_custom_command(OUTPUT ${eyetoy_audio_outputs}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/eyetoy_bozo_audio.py ${EYETOY_GAME_DIR} ${eyetoy_audio_gen} ${BOZO_ENGINE_DIR}
  DEPENDS ${eyetoy_audio_inputs} ${CMAKE_SOURCE_DIR}/tools/eyetoy_bozo_audio.py
          ${BOZO_ENGINE_DIR}/tools/native_irx/relocate.py ${BOZO_ENGINE_DIR}/tools/native_irx/recompile.py
  COMMENT "Statically recompiling the IOP modules")
add_custom_target(eyetoy_native_audio DEPENDS ${eyetoy_audio_outputs})
add_library(eyetoy_audio_code OBJECT ${eyetoy_audio_code})
target_link_libraries(eyetoy_audio_code PRIVATE bozo_runtime_headers)
target_compile_options(eyetoy_audio_code PRIVATE -O1 -w)

set(eyetoy_runtime_sources ${eyetoy_port_sources} $<TARGET_OBJECTS:eyetoy_audio_code>)
list(FILTER eyetoy_runtime_sources EXCLUDE REGEX "eyetoy_main\\.cpp$")

add_executable(eyetoy-headless runtime/eyetoy_main.cpp ${eyetoy_runtime_sources})
# The movies (runtime/eyetoy_movie.cpp) use libavcodec too: BozoEngine links the kit's static FFmpeg publicly but adds
# its headers to its own library only.
if(BOZO_FFMPEG_ROOT)
  set(eyetoy_ffmpeg_include "${BOZO_FFMPEG_ROOT}/include")
endif()
target_include_directories(eyetoy-headless PRIVATE ${eyetoy_ffmpeg_include})
target_link_libraries(eyetoy-headless PRIVATE eyetoy_game bozo_host)
target_include_directories(eyetoy-headless PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${eyetoy_audio_gen})
add_dependencies(eyetoy-headless eyetoy_native_audio)
target_compile_definitions(eyetoy-headless PRIVATE EYETOY_DEFAULT_ELF="${eyetoy_image}" EYETOY_DEFAULT_ISO="${EYETOY_ISO}")
if(MINGW)
  target_link_options(eyetoy-headless PRIVATE -static)
endif()
# The camera's video files (and, in the window build, the webcam): Windows' Media Foundation.
if(WIN32)
  # The EyeToy itself: WinUSB, and SetupAPI to bind it (runtime/eyetoy_ov519.cpp, runtime/eyetoy_winusb_setup.cpp).
  set(eyetoy_camera_libraries mfplat mfreadwrite mf mfuuid ole32 winusb setupapi newdev shell32)
  target_link_libraries(eyetoy-headless PRIVATE ${eyetoy_camera_libraries})
endif()

# The window build: the game's picture in an SDL3 window (no sound yet); --hidden renders offscreen for captures.
if(EYETOY_WINDOW)
  add_executable(eyetoy runtime/eyetoy_main.cpp ${eyetoy_runtime_sources})
  target_link_libraries(eyetoy PRIVATE eyetoy_game bozo_host bozo_app)
  target_include_directories(eyetoy PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${eyetoy_audio_gen} ${eyetoy_ffmpeg_include})
  add_dependencies(eyetoy eyetoy_native_audio)
  if(WIN32)
    target_link_libraries(eyetoy PRIVATE ${eyetoy_camera_libraries})
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The webcam and the EyeToy through Video4Linux2 (runtime/eyetoy_camera_v4l2.cpp); their JPEG pictures (the
    # EyeToy's, through gspca_ov519, and MJPEG webcams') through FFmpeg's libavcodec when it is installed.
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
      pkg_check_modules(EYETOY_AVCODEC IMPORTED_TARGET libavcodec libavutil)
    endif()
    if(EYETOY_AVCODEC_FOUND)
      target_link_libraries(eyetoy PRIVATE PkgConfig::EYETOY_AVCODEC)
      target_compile_definitions(eyetoy PRIVATE EYETOY_HAVE_AVCODEC)
    else()
      message(WARNING "No libavcodec: the EyeToy and MJPEG webcams cannot be read on Linux (YUYV webcams only)")
    endif()
  endif()
  target_compile_definitions(eyetoy PRIVATE EYETOY_WITH_WINDOW EYETOY_DEFAULT_ELF="${eyetoy_image}" EYETOY_DEFAULT_ISO="${EYETOY_ISO}")
  if(WIN32)
    # The window's icon (The Bozos' logo, EyeToy's variant; no game art), the UTF-8 manifest and the version information.
    enable_language(RC)
    set_source_files_properties(runtime/app/eyetoy.rc PROPERTIES OBJECT_DEPENDS
      "${CMAKE_SOURCE_DIR}/runtime/app/eyetoy.ico;${CMAKE_SOURCE_DIR}/runtime/app/eyetoy.manifest")
    target_sources(eyetoy PRIVATE runtime/app/eyetoy.rc)
  endif()
  if(EYETOY_GUI_SUBSYSTEM)
    # The launcher starts it: no console window; one file with the kit's static libraries.
    set_target_properties(eyetoy PROPERTIES WIN32_EXECUTABLE TRUE)
    if(MINGW)
      target_link_options(eyetoy PRIVATE -static)
    endif()
  endif()
  if(MINGW)
    get_filename_component(eyetoy_toolchain_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    add_custom_command(TARGET eyetoy POST_BUILD
      COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:eyetoy> -DSEARCH=${eyetoy_toolchain_bin}
              -P ${CMAKE_SOURCE_DIR}/cmake/copy_runtime_dlls.cmake)
  endif()
endif()
