cmake_minimum_required(VERSION 3.20)
project(moonlight_museum_recompiled VERSION 0.7.5 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# Reference loaders (src/runtime) on top of the format descriptions (src/formats).
add_library(mmr_runtime STATIC
  src/runtime/apu.cpp
  src/runtime/assets.cpp
  src/runtime/audio_stream.cpp
  src/runtime/bpe.cpp
  src/runtime/camera.cpp
  src/runtime/enemy_script.cpp
  src/runtime/game_data.cpp
  src/runtime/media.cpp
  src/runtime/object_system.cpp
  src/runtime/rom_patch.cpp
  src/runtime/objects.cpp
  src/runtime/rom.cpp
  src/runtime/save.cpp
  src/runtime/sha1.cpp
  src/runtime/game_loop.cpp
  src/runtime/game_objects.cpp
  src/runtime/game_driver.cpp
  src/runtime/game_session.cpp
  src/runtime/game_tick.cpp
  src/runtime/player_controller.cpp
  src/runtime/sound_driver.cpp
  src/runtime/stage.cpp
  src/runtime/stage_manager.cpp
  src/runtime/video.cpp
  src/runtime/wind_bullet.cpp)
target_include_directories(mmr_runtime PUBLIC src)

# --- rcheevos (RetroAchievements client library, MIT, third_party/rcheevos v12.5.0) ----
file(GLOB RCHEEVOS_SOURCES
     third_party/rcheevos/src/rc_client.c third_party/rcheevos/src/rc_compat.c
     third_party/rcheevos/src/rc_util.c third_party/rcheevos/src/rc_version.c
     third_party/rcheevos/src/rapi/*.c third_party/rcheevos/src/rcheevos/*.c third_party/rcheevos/src/rhash/*.c)
add_library(rcheevos STATIC ${RCHEEVOS_SOURCES})
target_include_directories(rcheevos PUBLIC third_party/rcheevos/include)
target_compile_definitions(rcheevos PUBLIC RC_CLIENT_SUPPORTS_HASH)
target_compile_options(rcheevos PRIVATE -w)

# --- SDL2 frontend (optional) ------------------------------------------------
find_package(SDL2 QUIET)
if(SDL2_FOUND)
  # The game: one program, named after the project.
  set(MMR_EXE moonlight-museum-recompiled)
  add_executable(${MMR_EXE} src/main.cpp src/runtime/sdl2_platform.cpp src/frontend/settings.cpp src/frontend/menu.cpp
                        src/frontend/lcd_filter.cpp src/frontend/lcd_effects.cpp src/frontend/backdrop.cpp src/frontend/backdrop_art.cpp src/frontend/extras.cpp src/frontend/audio_post.cpp
                        src/frontend/achievements.cpp src/frontend/png.cpp src/frontend/discord.cpp src/frontend/game_files.cpp src/frontend/setup_screen.cpp)
  target_compile_definitions(${MMR_EXE} PRIVATE MMR_VERSION="${PROJECT_VERSION}")
  find_package(CURL REQUIRED)
  find_package(ZLIB REQUIRED)
  # Windows: SDL2main (WinMain) calls into SDL2, so it has to come first on the link line.
  set(MMR_SDL SDL2::SDL2)
  if(WIN32 AND TARGET SDL2::SDL2main)
    set(MMR_SDL SDL2::SDL2main SDL2::SDL2)
  endif()
  target_link_libraries(${MMR_EXE} PRIVATE mmr_runtime ${MMR_SDL} rcheevos CURL::libcurl ZLIB::ZLIB)
  if(WIN32)
    # A window program (no console; messages go to the log file), with its icon.
    enable_language(RC)
    target_sources(${MMR_EXE} PRIVATE packaging/windows/app.rc)
    target_compile_definitions(${MMR_EXE} PRIVATE MMR_VERSION_RC=${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0)
    set_target_properties(${MMR_EXE} PROPERTIES WIN32_EXECUTABLE ON)
    target_link_libraries(${MMR_EXE} PRIVATE comdlg32)
    if(MINGW)
      target_link_options(${MMR_EXE} PRIVATE -static-libgcc -static-libstdc++)
    endif()
  endif()
else()
  message(STATUS "SDL2 not found: the moonlight-museum-recompiled executable is not built (install libsdl2-dev)")
endif()

# Developer tools and tests live outside the public repository; a checkout that has them
# builds them too.
include(${CMAKE_CURRENT_SOURCE_DIR}/dev.cmake OPTIONAL)
