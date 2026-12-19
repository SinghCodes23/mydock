cmake_minimum_required(VERSION 3.20)
project(mydock VERSION 1.2.0 LANGUAGES C CXX)

if(WIN32)
  enable_language(RC)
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
  add_library(mydock_common STATIC src/Config.cpp src/Update.cpp)
  target_include_directories(mydock_common PUBLIC src)
  target_link_libraries(mydock_common PUBLIC shell32 ole32 user32 winhttp)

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
    src/AppFront.cpp
    src/Lyrics.cpp
    src/NotifListener.cpp
    src/Launcher.cpp
      src/Answers.cpp
      src/Convert.cpp
      src/PdfImage.cpp
      src/Currency.cpp
    src/FileSearch.cpp
    src/FileIndex.cpp
    src/SysControl.cpp
    src/Radios.cpp
    package/mydock.rc
    src/third_party/miniz.c)

  target_link_libraries(mydock PRIVATE
    mydock_common
    d2d1 dwrite d3d11 dxgi dcomp dwmapi
    windowscodecs shlwapi shcore
    user32 gdi32 ole32 shell32 uuid advapi32 winhttp windowsapp powrprof psapi wbemuuid oleaut32)

  set_target_properties(mydock PROPERTIES OUTPUT_NAME "mydock")
  # package/mydock.rc embeds our own manifest (package identity link): stop the linker adding a second one (CVT1100)
  target_link_options(mydock PRIVATE /MANIFEST:NO)

  # Put the package files next to the exe so the tray's "Set up notification reading" works straight from a Visual Studio build
  add_custom_command(TARGET mydock POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/package/AppxManifest.xml" "${CMAKE_SOURCE_DIR}/package/register.ps1" "$<TARGET_FILE_DIR:mydock>"
      VERBATIM)

  # miniz is third-party C: no warnings noise
  set_source_files_properties(src/third_party/miniz.c PROPERTIES COMPILE_OPTIONS "/W0")

  # The settings app (Phase 5 begins): edits config.json and tells the running notch to reload
  add_executable(mydock_control WIN32 src/control/main.cpp src/control/control.rc)
  target_link_libraries(mydock_control PRIVATE mydock_common gdi32 dwmapi shcore)

  # Throw-away spike: can a sparse-package identity read other apps' notifications? (see spike/notiflistener/README.md)
  option(MYDOCK_BUILD_SPIKE "Build the notification listener spike" ON)
  if(MYDOCK_BUILD_SPIKE)
  add_executable(notiflistener spike/notiflistener/main.cpp spike/notiflistener/notiflistener.rc)
  target_link_libraries(notiflistener PRIVATE windowsapp ole32 user32)
  target_link_options(notiflistener PRIVATE /MANIFEST:NO)
  endif()
elseif(UNIX AND NOT APPLE)
  enable_testing()
  add_subdirectory(src/linux)

  set(CPACK_PACKAGE_NAME "mydock")
  set(CPACK_PACKAGE_VENDOR "SinghCodes23")
  set(CPACK_PACKAGE_CONTACT "SinghCodes23 <https://github.com/SinghCodes23/mydock/issues>")
  set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Dynamic Island-inspired desktop notch for Linux")
  set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/SinghCodes23/mydock")
  set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
  set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
  set(CPACK_GENERATOR "DEB;RPM;TGZ")
  set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
  set(CPACK_DEBIAN_PACKAGE_DEPENDS "libgtk-4-1, libcairo2, libglib2.0-0t64 | libglib2.0-0, libcurl4t64 | libcurl4, libstdc++6")
  set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "libgtk4-layer-shell0, wireplumber | pulseaudio-utils, network-manager, bluez")
  set(CPACK_RPM_PACKAGE_LICENSE "MIT")
  set(CPACK_RPM_PACKAGE_GROUP "User Interface/Desktops")
  set(CPACK_RPM_PACKAGE_REQUIRES "gtk4, cairo, glib2, libcurl")
  include(CPack)
else()
  message(FATAL_ERROR "mydock currently supports Windows (MSVC) and Linux (GTK4).")
endif()
