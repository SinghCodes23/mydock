cmake_minimum_required(VERSION 3.20)
project(mydock LANGUAGES C CXX RC)

if(NOT MSVC)
  message(FATAL_ERROR "mydock targets MSVC + Windows SDK (Windows 10 2004+/Windows 11).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

# Static CRT: no VC++ redist, fewer mapped DLLs, lower working set.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
                        _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000007)

add_compile_options(/utf-8)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/W4>  $<$<COMPILE_LANGUAGE:CXX>:/permissive->
                    $<$<COMPILE_LANGUAGE:CXX>:/Zc:__cplusplus> $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
add_compile_options("$<$<CONFIG:Release>:/O2;/Gy;/Gw;/GL;/GS->")
add_link_options("$<$<CONFIG:Release>:/OPT:REF;/OPT:ICF;/LTCG>")

# Shared between mydock.exe and (Phase 5) mydock_control.exe
add_library(mydock_common STATIC src/Config.cpp)
target_include_directories(mydock_common PUBLIC src)
target_link_libraries(mydock_common PUBLIC shell32 ole32 user32)

add_executable(mydock WIN32
  src/main.cpp
  src/NotchWindow.cpp
  src/NotchRender.cpp
  src/Icons.cpp
  src/AppLaunch.cpp
  src/PopupMenu.cpp
  src/ContextGuard.cpp
  src/DropTarget.cpp
  src/FileShelf.cpp
  src/MediaSession.cpp
  src/AppVolume.cpp
  src/Lyrics.cpp
  src/third_party/miniz.c)

target_link_libraries(mydock PRIVATE
  mydock_common
  d2d1 dwrite d3d11 dxgi dcomp dwmapi
  windowscodecs shlwapi shcore
  user32 gdi32 ole32 shell32 uuid advapi32 winhttp windowsapp)

set_target_properties(mydock PROPERTIES OUTPUT_NAME "mydock")

# miniz is third-party C: no warnings noise
set_source_files_properties(src/third_party/miniz.c PROPERTIES COMPILE_OPTIONS "/W0")

# Throw-away spike: can a sparse-package identity read other apps' notifications? (see spike/notiflistener/README.md)
add_executable(notiflistener spike/notiflistener/main.cpp spike/notiflistener/notiflistener.rc)
target_link_libraries(notiflistener PRIVATE windowsapp ole32 user32)
target_link_options(notiflistener PRIVATE /MANIFEST:NO)
