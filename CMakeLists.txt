cmake_minimum_required(VERSION 3.20)
project(pm2x LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(pm2_retail_core STATIC
  src/audio.cpp
  src/display_palette.cpp
  src/game_state_view.cpp
  src/lb4.cpp
  src/lbx.cpp
  src/mmd_player.cpp
  src/musha_collision.cpp
  src/musha_contract.cpp
  src/musha_presentation.cpp
  src/musha_resources.cpp
  src/musha_runtime.cpp
  src/native_api.cpp
  src/new_game_setup.cpp
  src/pc98_child_runtime.cpp
  src/pc98_code01_services.cpp
  src/pc98_ending_editor.cpp
  src/pc98_graphics_recorder.cpp
  src/pc98_guest_buffers.cpp
  src/pc98_host_input.cpp
  src/pc98_icon88_data.cpp
  src/pc98_indexed_surface.cpp
  src/pc98_mouse_cursor.cpp
  src/pc98_palette.cpp
  src/pc98_pattern_bank.cpp
  src/pc98_resource_catalog.cpp
  src/pc98_save.cpp
  src/pc98_script_session.cpp
  src/pc98_script_session_natives.cpp
  src/pc98_script_session_natives_editor.cpp
  src/pc98_script_session_natives_effects.cpp
  src/pc98_script_session_natives_gameplay.cpp
  src/pc98_script_session_natives_graph.cpp
  src/pc98_script_session_natives_input_musha.cpp
  src/pc98_script_session_natives_text.cpp
  src/pc98_script_session_save.cpp
  src/pc98_script_session_visual.cpp
  src/pc98_shell_presentation.cpp
  src/pc98_shift_jis.cpp
  src/pc98_source_page_renderer.cpp
  src/pc98_system_palette.cpp
  src/pc98_text.cpp
  src/pc98_tick_scheduler.cpp
  src/pc98_video_commands.cpp
  src/pc98_video_effects.cpp
  src/pc98_video_graph.cpp
  src/pc98_video_musha.cpp
  src/pc98_video_presenter.cpp
  src/pc98_video_state.cpp
  src/pc98_video_wid.cpp
  src/pc98_vtx_writer.cpp
  src/pm2_renderer_pc98_native.cpp
  src/pmbasic_guest_memory.cpp
  src/pmbasic_lexer.cpp
  src/pmbasic_parser.cpp
  src/pmbasic_runtime.cpp
  src/pt1.cpp
  src/resource_index.cpp
  src/resource_provider.cpp
  src/retail_session.cpp
  src/retail_shell_bridge.cpp
  src/script_decoder.cpp
  src/script_provider.cpp
  src/sha256.cpp
  src/shell.cpp
  src/ui_focus.cpp
  src/ui_input_router.cpp
  src/ui_layout_registry.cpp
  src/ui_layout_snapshot.cpp
  src/version.cpp
  src/wwmusha_adapter.cpp
)
target_include_directories(pm2_retail_core PUBLIC include)
target_compile_definitions(pm2_retail_core PUBLIC
  PM2X_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# The default bridge builds without bundled Munt sources. It exposes the
# project's no-Munt fallback; actual MT-32 emulation remains an optional
# external dependency and is not part of this source-only archive.
add_library(pm2x_mt32_bridge STATIC src/mt32_synth.cpp)
target_include_directories(pm2x_mt32_bridge PUBLIC include)
target_link_libraries(pm2x_mt32_bridge PUBLIC pm2_retail_core ${CMAKE_DL_LIBS})

# Munt is optional and must come from the user's system. The MT-32 ROM images
# are separately supplied by the user at runtime and are never packaged here.
option(PM2X_ENABLE_MT32EMU "Enable the external libmt32emu backend when found" ON)
if(PM2X_ENABLE_MT32EMU)
  find_path(PM2X_MT32EMU_INCLUDE_DIR NAMES mt32emu/mt32emu.h)
  set(_pm2x_saved_library_suffixes "${CMAKE_FIND_LIBRARY_SUFFIXES}")
  set(CMAKE_FIND_LIBRARY_SUFFIXES "${CMAKE_SHARED_LIBRARY_SUFFIX}")
  find_library(PM2X_MT32EMU_LIBRARY NAMES mt32emu)
  set(CMAKE_FIND_LIBRARY_SUFFIXES "${_pm2x_saved_library_suffixes}")
  if(PM2X_MT32EMU_INCLUDE_DIR AND PM2X_MT32EMU_LIBRARY)
    target_include_directories(pm2x_mt32_bridge PRIVATE
      "${PM2X_MT32EMU_INCLUDE_DIR}")
    target_link_libraries(pm2x_mt32_bridge PUBLIC
      "${PM2X_MT32EMU_LIBRARY}")
    target_compile_definitions(pm2x_mt32_bridge PRIVATE PM2X_HAS_MT32EMU=1)
  else()
    message(STATUS
      "libmt32emu not found; MT-32 MIDI playback will report unavailable")
  endif()
endif()

# BSD-2-Clause 98fmplayer: only the headless PMD and OPNA core is built.
set(FM98_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/98fmplayer)
add_library(pm2x_fm98 STATIC
  src/fm98.c
  ${FM98_DIR}/fmdriver/fmdriver_pmd.c
  ${FM98_DIR}/fmdriver/fmdriver_common.c
  ${FM98_DIR}/fmdriver/ppz8.c
  ${FM98_DIR}/libopna/opna.c
  ${FM98_DIR}/libopna/opnafm.c
  ${FM98_DIR}/libopna/opnassg.c
  ${FM98_DIR}/libopna/opnassg-sinc-c.c
  ${FM98_DIR}/libopna/opnadrum.c
  ${FM98_DIR}/libopna/opnaadpcm.c
  ${FM98_DIR}/libopna/opnatimer.c)
set_target_properties(pm2x_fm98 PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_include_directories(pm2x_fm98 PUBLIC include PRIVATE ${FM98_DIR})

find_library(PM2X_SDL2_LIBRARY NAMES SDL2 SDL2-2.0 libSDL2-2.0.so.0 SDL2-2.0.so.0 REQUIRED)
find_package(Threads REQUIRED)
add_executable(pm2x src/native_main.cpp src/sdl_audio.cpp src/fluid_gm.cpp)
target_include_directories(pm2x PRIVATE include)
target_link_libraries(pm2x PRIVATE pm2_retail_core pm2x_mt32_bridge pm2x_fm98 ${PM2X_SDL2_LIBRARY} ${CMAKE_DL_LIBS} Threads::Threads)
install(TARGETS pm2x RUNTIME DESTINATION bin)
install(FILES LICENSE THIRD_PARTY_NOTICES.md DESTINATION share/licenses/pm2x)
install(FILES third_party/98fmplayer/LICENSE DESTINATION share/licenses/pm2x RENAME 98fmplayer-LICENSE)
include(CTest)
if(BUILD_TESTING)
  add_executable(fm98_backend tests/fm98_backend.c)
  target_link_libraries(fm98_backend PRIVATE pm2x_fm98)
  add_test(NAME fm98_backend COMMAND fm98_backend)
  foreach(test IN ITEMS q08_mmd_stream pc98_mouse_cursor_source pc98_xline_raster pc98_pattern_bank_dispatch pc98_userwait_source pc98_bbc_loop)
    add_executable(${test} tests/${test}.cpp)
    target_link_libraries(${test} PRIVATE pm2_retail_core)
    add_test(NAME ${test} COMMAND ${test})
  endforeach()
  add_test(NAME native_self_test COMMAND pm2x --self-test)
  add_test(NAME sdl_self_test COMMAND pm2x --sdl-self-test)
  set_tests_properties(sdl_self_test PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
endif()

if(BUILD_TESTING)
  set(PM2X_JP_TEST_DATA "" CACHE PATH "Optional Japanese PC-98 retail directory")
  set(PM2X_JP_TEST_FONT "" CACHE FILEPATH "Optional PC-98 bitmap font for retail tests")
  add_executable(pc98_all_windows tests/pc98_all_windows.cpp)
  target_link_libraries(pc98_all_windows PRIVATE pm2_retail_core)
  add_test(NAME pc98_all_windows COMMAND pc98_all_windows
    "${PM2X_JP_TEST_DATA}" "${PM2X_JP_TEST_FONT}")
  set_tests_properties(pc98_all_windows PROPERTIES SKIP_RETURN_CODE 77)
  foreach(test IN ITEMS pc98_opening_startup pc98_opening_present)
    add_executable(${test} tests/${test}.cpp)
    target_link_libraries(${test} PRIVATE pm2_retail_core ${PM2X_SDL2_LIBRARY})
    add_test(NAME ${test} COMMAND ${test} "${PM2X_JP_TEST_DATA}" "${PM2X_JP_TEST_FONT}")
    set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
  endforeach()
endif()
