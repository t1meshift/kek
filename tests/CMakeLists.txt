# Engine unit tests. Unity plus CTest, and nothing else: no SDL3, no fork, no
# prebuilt library, because the same suite has to build for foreign targets
# (DJGPP, for the 486) and run there under an emulator. Each file is its own
# executable, so a crash in one suite cannot take the others with it.

######## Unity ########
# Built here from its one source file rather than through Unity's own
# CMakeLists — see the FetchContent_Declare in the top-level CMakeLists.txt.
# Vendored, so it does not get kek_target_warnings, the same as imgui.
add_library(unity STATIC
  ${KEK_UNITY_DIR}/src/unity.c
)
set_target_properties(unity PROPERTIES
  C_STANDARD 99
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS OFF
)
target_include_directories(unity PUBLIC
  ${KEK_UNITY_DIR}/src
)

# Under DJGPP every suite takes dos_startup.c, which has crt0 lock the
# program's memory before main (the file says why).
function(kek_dos_startup name)
  if(DJGPP)
    target_sources(${name} PRIVATE dos_startup.c)
  endif()
endfunction()

# kek_add_test(<name> [extra sources...]) builds tests/<name>.c into an
# executable of the same name and registers it with CTest. Limits a test
# needs smaller than usual — a full arena, a full handle table — it sets up
# itself, through the KEK_desc and the block it hands kek_init.
function(kek_add_test name)
  add_executable(${name} ${name}.c ${ARGN})
  set_target_properties(${name} PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
  )
  kek_target_warnings(${name})
  target_link_libraries(${name} PRIVATE kek unity)
  kek_dos_startup(${name})
  add_test(NAME ${name} COMMAND ${name})
endfunction()

kek_add_test(test_asset_memory)
kek_add_test(test_cfg)
kek_add_test(test_settings test_support.c)
kek_add_test(test_audio test_support.c)
kek_add_test(test_file_sound test_support.c)
kek_add_test(test_music test_support.c)
kek_add_test(test_file_music test_support.c)
kek_add_test(test_dos_sb_ring)
target_include_directories(test_dos_sb_ring PRIVATE "${PROJECT_SOURCE_DIR}/template/platform/dos")
kek_add_test(test_memory)
kek_add_test(test_math)
kek_add_test(test_palette)
kek_add_test(test_2d_clip_line)
kek_add_test(test_pool test_support.c)
kek_add_test(test_file_image test_support.c)
kek_add_test(test_file_palette test_support.c)
kek_add_test(test_file_model test_support.c)
kek_add_test(test_file_sprite test_support.c)
kek_add_test(test_sprite test_support.c)
kek_add_test(test_render_2d test_support.c)
kek_add_test(test_render_3d test_support.c)
kek_add_test(test_render_target test_support.c)
kek_add_test(test_texture_sample test_support.c)
kek_add_test(test_clip_near)
kek_add_test(test_input test_support.c)
kek_add_test(test_mouse test_support.c)
kek_add_test(test_collide)
kek_add_test(test_brush test_support.c)
kek_add_test(test_anim test_support.c)
kek_add_test(test_level test_support.c)
kek_add_test(test_file_level test_support.c)
kek_add_test(test_light test_support.c)

kek_add_test(test_camera_clip test_support.c)
kek_add_test(test_affine test_support.c)
kek_add_test(test_perspective test_support.c)
kek_add_test(test_sky test_support.c)

# The profiler's suite runs against a kek built with KEK_PROFILE. When the
# build's own kek is not, a second copy of the library is built here with it,
# so that every build, CI's included, compiles the profiler's hooks with its
# warnings and checks what they count.
if(KEK_PROFILE)
  kek_add_test(test_profile test_support.c)
else()
  list(TRANSFORM KEK_ENGINE_SOURCES PREPEND "${PROJECT_SOURCE_DIR}/" OUTPUT_VARIABLE KEK_PROFILED_SOURCES)
  add_library(kek_profiled STATIC ${KEK_PROFILED_SOURCES})
  set_target_properties(kek_profiled PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
  )
  kek_target_warnings(kek_profiled)
  target_include_directories(kek_profiled PUBLIC "${PROJECT_SOURCE_DIR}/kek/include")
  target_compile_definitions(kek_profiled PUBLIC
    KEK_TARGET_FPS=${KEK_TARGET_FPS}u
    KEK_PALETTE_SHADING_LEVELS=${KEK_PALETTE_SHADING_LEVELS}
    KEK_PROFILE=1
  )
  if(UNIX OR DJGPP)
    target_link_libraries(kek_profiled PUBLIC m)
  endif()
  # kek_add_test's, linked to this copy. test_support.c is compiled into the
  # suite, so it sees the same KEK_engine.
  add_executable(test_profile test_profile.c test_support.c)
  set_target_properties(test_profile PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
  )
  kek_target_warnings(test_profile)
  target_link_libraries(test_profile PRIVATE kek_profiled unity)
  kek_dos_startup(test_profile)
  add_test(NAME test_profile COMMAND test_profile)
endif()
