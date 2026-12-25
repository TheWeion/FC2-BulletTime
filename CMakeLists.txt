# FC2 Bullet Time - an FCSE plugin. See README.md.
cmake_minimum_required(VERSION 3.21)

# Static CRT (/MT), matching FCSE.exe; must be set before project() to take effect.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(BulletTime CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "BulletTime must be built 32-bit (x86): Far Cry 2 is a 32-bit process.")
endif()

add_library(BulletTime SHARED
  src/main.cpp
  src/animation.cpp
  src/clock.cpp
  src/hud.cpp
  src/player.cpp
  src/rounds.cpp
  src/screen.cpp
  src/sound.cpp
  src/thrown.cpp
)
target_include_directories(BulletTime PRIVATE src external/fcse)
target_link_libraries(BulletTime PRIVATE winmm)
set_target_properties(BulletTime PROPERTIES OUTPUT_NAME "BulletTime" PREFIX "" CXX_STANDARD 20)

if(MINGW)
  # No runtime DLLs to ship beside the plugin.
  target_link_options(BulletTime PRIVATE -static -static-libgcc -static-libstdc++)
  # The game calls in with its stack aligned to only 4, and is handed buffers it needs aligned to 16.
  target_compile_options(BulletTime PRIVATE -Wall -Wextra -mstackrealign)
endif()
