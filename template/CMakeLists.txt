# A game on kek, as a project of its own. Copy this directory out of kek's tree
# to start one; nothing in it refers back except through KEK_DIR below.
#
#   cmake -B build -DKEK_DIR=/path/to/kek        # build kek from its source tree
#   cmake -B build -DCMAKE_PREFIX_PATH=<prefix>  # or use an installed kek
#   cmake --build build
#
# Targets:
#   game_sdl       the game in a window (SDL3), or as a page under Emscripten
#   game_headless  the game with no window: scripted keys in, PNG frames out
#   game_core      the game itself, linked into both
#   game_level_export  writes the level, src/level.c, to level.klf; the build
#                  runs it and puts the file with the assets
cmake_minimum_required(VERSION 3.20)

project(game VERSION 0.1.0 LANGUAGES C)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

######## kek ########
set(KEK_DIR "" CACHE PATH "kek source tree to build the engine from; empty means find_package(kek)")
if(NOT TARGET kek::kek)
  if(KEK_DIR)
    # As a subdirectory kek builds its library and nothing else.
    add_subdirectory("${KEK_DIR}" "${CMAKE_BINARY_DIR}/kek")
  else()
    find_package(kek REQUIRED)
  endif()
endif()

# Binaries in one place, next to the assets they load, whatever the generator.
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  get_property(GAME_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(NOT GAME_MULTI_CONFIG AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
  endif()
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIG>")
else()
  # Inside another project (kek's own tree builds the template to keep it
  # compiling): a directory of our own, or our assets/ would be replaced on
  # top of the parent's, and two copies racing in a parallel build fail.
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
endif()

######## SDL3 ########
# A system SDL3 if there is one, fetched and built from source otherwise.
option(KEK_FETCH_DEPS "Resolve dependencies automatically (system package or FetchContent)" ON)
set(KEK_SDL3_TAG "release-3.4.2" CACHE STRING "SDL3 git tag to fetch")
if(NOT DJGPP AND NOT TARGET SDL3::SDL3)
  if(KEK_FETCH_DEPS)
    if(NOT EMSCRIPTEN)
      find_package(SDL3 QUIET)
    endif()
    if(NOT SDL3_FOUND)
      if(EMSCRIPTEN)
        # Keep SDL_AUDIO enabled under Emscripten for WebAudio output.
        set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
        set(SDL_DIALOG OFF CACHE BOOL "" FORCE)
        set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
        set(SDL_POWER OFF CACHE BOOL "" FORCE)
        set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
      endif()
      include(FetchContent)
      FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        ${KEK_SDL3_TAG}
        GIT_SHALLOW    TRUE
      )
      FetchContent_MakeAvailable(SDL3)
    endif()
  else()
    find_package(SDL3 REQUIRED)
  endif()
endif()

######## Warnings ########
option(KEK_WERROR "Treat compiler warnings as errors" OFF)

function(game_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    if(KEK_WERROR)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
endfunction()

######## The game ########
# Add new .c files here. Everything platform-free goes in game_core, so the
# window and the headless runner always run the same game.
add_library(game_core STATIC
  src/game.h
  src/game.c
  src/level.h
  src/player.h
  src/player.c
  src/enemy.h
  src/enemy.c
  src/settings.h
  src/settings.c
)
set_target_properties(game_core PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
game_warnings(game_core)
target_include_directories(game_core PUBLIC src)
target_link_libraries(game_core PUBLIC kek::kek)

######## The level ########
# src/level.c is the level as data and a program that writes it to
# level.klf, which the game loads from its assets. The build runs it, so
# editing level.c and building is all a new level takes. It is built with
# the game's compiler and has to run where the build does: under Emscripten
# the toolchain runs it with node (CMAKE_CROSSCOMPILING_EMULATOR), reaching
# the real file system through NODERAWFS; a cross build with no emulator
# (DJGPP) needs one built for the host, named in GAME_LEVEL_EXPORTER.
set(GAME_LEVEL_EXPORTER "" CACHE FILEPATH
    "game_level_export built for the machine the build runs on, for a cross build that cannot run its own")
add_executable(game_level_export
  src/level.h
  src/level.c
  platform/platform_assets_fs.h
  platform/platform_assets_fs.c
)
set_target_properties(game_level_export PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
game_warnings(game_level_export)
target_include_directories(game_level_export PRIVATE src platform)
target_link_libraries(game_level_export PRIVATE kek::kek)
if(EMSCRIPTEN)
  target_link_options(game_level_export PRIVATE "-sNODERAWFS=1")
endif()

if(GAME_LEVEL_EXPORTER)
  set(GAME_LEVEL_EXPORT_COMMAND "${GAME_LEVEL_EXPORTER}")
elseif(CMAKE_CROSSCOMPILING AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
  message(FATAL_ERROR "game_level_export cannot run on this machine: build the template natively once "
                      "and pass its game_level_export as -DGAME_LEVEL_EXPORTER=<path>")
else()
  # A target name: CMake runs it through the emulator when there is one.
  set(GAME_LEVEL_EXPORT_COMMAND game_level_export)
endif()
set(GAME_LEVEL_FILE "${CMAKE_CURRENT_BINARY_DIR}/level.klf")
add_custom_command(
  OUTPUT "${GAME_LEVEL_FILE}"
  COMMAND ${GAME_LEVEL_EXPORT_COMMAND} "${GAME_LEVEL_FILE}"
  DEPENDS game_level_export
  COMMENT "Writing level.klf from src/level.c"
  VERBATIM
)
add_custom_target(game_level DEPENDS "${GAME_LEVEL_FILE}")

######## Headless ########
if(NOT EMSCRIPTEN)
  add_executable(game_headless
    platform/main_headless.c
    platform/png_write.h
    platform/png_write.c
    platform/platform_assets_fs.h
    platform/platform_assets_fs.c
    platform/profile_report.h
    platform/profile_report.c
  )
  set_target_properties(game_headless PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  game_warnings(game_headless)
  target_include_directories(game_headless PRIVATE platform)
  target_link_libraries(game_headless PRIVATE game_core)

  # One model as the engine draws it, from all sides, as a PNG. The check for
  # a model out of Blender; see the comment in platform/model_view.c.
  add_executable(game_model_view
    platform/model_view.c
    platform/png_write.h
    platform/png_write.c
    platform/platform_assets_fs.h
    platform/platform_assets_fs.c
  )
  set_target_properties(game_model_view PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  game_warnings(game_model_view)
  target_include_directories(game_model_view PRIVATE platform)
  target_link_libraries(game_model_view PRIVATE kek::kek)

  # Both executables read "./assets/", so the assets go next to them, the
  # level with them. One target copies them for both; two post-build steps
  # would race.
  add_custom_target(game_assets
    COMMAND ${CMAKE_COMMAND} -E remove_directory "$<TARGET_FILE_DIR:game_headless>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:game_headless>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy "${GAME_LEVEL_FILE}" "$<TARGET_FILE_DIR:game_headless>/assets/level.klf"
    DEPENDS "${GAME_LEVEL_FILE}"
    COMMENT "Replacing assets directory next to the game executables"
  )
  add_dependencies(game_headless game_assets)

  # ctest runs the game for a second with W held: it has to get through
  # its scene's enter, update and render and write a frame.
  enable_testing()
  add_test(NAME game_headless_smoke
    COMMAND game_headless --frames 30 --hold w:0-29
            --shot "${CMAKE_CURRENT_BINARY_DIR}/game_headless_smoke.png"
    WORKING_DIRECTORY "$<TARGET_FILE_DIR:game_headless>"
  )
endif()

######## Window ########
if(TARGET SDL3::SDL3)
  add_executable(game_sdl
    platform/main_sdl.c
    platform/platform_assets_fs.h
    platform/platform_assets_fs.c
  )
  set_target_properties(game_sdl PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  game_warnings(game_sdl)
  target_include_directories(game_sdl PRIVATE platform)
  target_link_libraries(game_sdl PRIVATE game_core SDL3::SDL3)

  if(WIN32)
    add_custom_command(TARGET game_sdl POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:game_sdl>"
      VERBATIM
    )
  endif()

  if(EMSCRIPTEN)
    # One self-contained page: index.html + .js + .wasm, assets embedded and
    # mounted at /assets, so "./assets/" keeps working. The level is
    # written into the build tree, so it is embedded on its own.
    set(GAME_WEB_SHELL "${CMAKE_CURRENT_SOURCE_DIR}/platform/web/shell.html")
    file(GLOB_RECURSE GAME_WEB_ASSET_FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/*")
    set_target_properties(game_sdl PROPERTIES
      OUTPUT_NAME "index"
      SUFFIX ".html"
      LINK_DEPENDS "${GAME_WEB_SHELL};${GAME_WEB_ASSET_FILES};${GAME_LEVEL_FILE}"
    )
    add_dependencies(game_sdl game_level)
    # SHELL: keeps the two --embed-file together with their arguments;
    # CMake would otherwise drop the second as a duplicate option.
    target_link_options(game_sdl PRIVATE
      "SHELL:--embed-file ${CMAKE_CURRENT_SOURCE_DIR}/assets@/assets"
      "SHELL:--embed-file ${GAME_LEVEL_FILE}@/assets/level.klf"
      "--shell-file" "${GAME_WEB_SHELL}"
      "-sINITIAL_MEMORY=33554432"
      "-sALLOW_MEMORY_GROWTH=0"
      "-sEXIT_RUNTIME=0"
    )
  else()
    add_dependencies(game_sdl game_assets)
  endif()
endif()

######## DOS ########
# VGA mode 13h and an IRQ1 keyboard handler, straight to the hardware, for a
# 486 or a Pentium under DOS; see platform/dos/main_dos.c. Built with kek's
# cmake/toolchain-djgpp.cmake and a host-built exporter for the level:
#
#   cmake -S . -B build-dos -DCMAKE_TOOLCHAIN_FILE=<kek>/cmake/toolchain-djgpp.cmake \
#         -DKEK_DIR=<kek> -DGAME_LEVEL_EXPORTER=<native build>/game_level_export
#
# DOS without a long-file-name driver cuts names to 8.3: grunt_atlas.kif is
# found as GRUNT_AT.KIF, so keep asset names unique in their first eight
# characters.
if(DJGPP)
  add_executable(game_dos
    platform/dos/main_dos.c
    platform/dos/platform_dos_clock.h
    platform/dos/platform_dos_clock.c
    platform/dos/platform_dos_keyboard.h
    platform/dos/platform_dos_keyboard.c
    platform/dos/platform_dos_mouse.h
    platform/dos/platform_dos_mouse.c
    platform/dos/platform_dos_sb.h
    platform/dos/platform_dos_sb_ring.h
    platform/dos/platform_dos_sb.c
    platform/platform_assets_fs.h
    platform/platform_assets_fs.c
    platform/profile_report.h
    platform/profile_report.c
  )
  # DJGPP's <dpmi.h>/<go32.h> hide the declarations the DOS layer needs
  # behind __STRICT_ANSI__, which -std=c99 sets; the game itself stays strict.
  set_target_properties(game_dos PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS ON)
  game_warnings(game_dos)
  target_include_directories(game_dos PRIVATE platform)
  target_link_libraries(game_dos PRIVATE game_core)
  add_custom_command(TARGET game_dos POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E remove_directory "$<TARGET_FILE_DIR:game_dos>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:game_dos>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy "${GAME_LEVEL_FILE}" "$<TARGET_FILE_DIR:game_dos>/assets/level.klf"
    COMMENT "Replacing assets directory next to game_dos"
    VERBATIM
  )
  add_dependencies(game_dos game_level)
endif()
