include(GNUInstallDirs)

option(MYDOCK_BUILD_GUI "Build GTK4 GUI" ON)
option(MYDOCK_BUILD_TESTS "Build Linux core unit tests" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

find_package(Threads REQUIRED)

# Pure C++20 Linux core library (zero GTK/GLib/libcurl dependencies).
set(MYDOCK_MINIZ_C "${CMAKE_SOURCE_DIR}/src/third_party/miniz.c")
set_source_files_properties("${MYDOCK_MINIZ_C}" PROPERTIES
  LANGUAGE C
  COMPILE_OPTIONS "-w"
)

add_library(mydock_linux_core STATIC
  core/Version.cpp
  core/Spring.cpp
  core/Config.cpp
  core/TimerEngine.cpp
  core/FileShelf.cpp
  core/LauncherCore.cpp
  core/LyricsParser.cpp
  core/SysInfo.cpp
  "${MYDOCK_MINIZ_C}"
)
target_include_directories(mydock_linux_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_SOURCE_DIR}/src"
)
target_link_libraries(mydock_linux_core PUBLIC Threads::Threads)
target_compile_options(mydock_linux_core PRIVATE
  $<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic>
)

if(MYDOCK_BUILD_TESTS)
  add_executable(mydock_linux_tests tests/test_core.cpp)
  target_link_libraries(mydock_linux_tests PRIVATE mydock_linux_core)
  target_compile_options(mydock_linux_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME mydock_linux_core_tests COMMAND mydock_linux_tests)
endif()

if(MYDOCK_BUILD_GUI)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4)
  pkg_check_modules(LIBCURL REQUIRED IMPORTED_TARGET libcurl)
  pkg_check_modules(GTK4_LAYER_SHELL IMPORTED_TARGET gtk4-layer-shell-0)

  add_executable(mydock
    main.cpp
    platform/IpcServer.cpp
    platform/MediaMpris.cpp
    platform/NotifDbus.cpp
    platform/HttpClient.cpp
    ui/NotchRenderer.cpp
    ui/NotchApp.cpp
  )
  target_include_directories(mydock PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/src"
  )
  target_link_libraries(mydock PRIVATE
    mydock_linux_core
    PkgConfig::GTK4
    PkgConfig::LIBCURL
    Threads::Threads
  )
  target_compile_options(mydock PRIVATE -Wall -Wextra)
  if(GTK4_LAYER_SHELL_FOUND)
    target_link_libraries(mydock PRIVATE PkgConfig::GTK4_LAYER_SHELL)
    target_compile_definitions(mydock PRIVATE MYDOCK_HAS_LAYER_SHELL=1)
  endif()

  add_executable(mydock-control
    control/main.cpp
    platform/IpcServer.cpp
  )
  target_include_directories(mydock-control PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/src"
  )
  target_link_libraries(mydock-control PRIVATE
    mydock_linux_core
    PkgConfig::GTK4
    Threads::Threads
  )
  target_compile_options(mydock-control PRIVATE -Wall -Wextra)

  install(TARGETS mydock mydock-control
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
  )
  install(FILES
    "${CMAKE_SOURCE_DIR}/packaging/linux/desktop/mydock.desktop"
    "${CMAKE_SOURCE_DIR}/packaging/linux/desktop/mydock-control.desktop"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
  )
  install(FILES
    "${CMAKE_SOURCE_DIR}/packaging/linux/desktop/io.github.singhcodes23.mydock.metainfo.xml"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo"
  )
  install(FILES
    "${CMAKE_SOURCE_DIR}/assets/mydock.png"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512@2/apps"
    RENAME "mydock.png"
  )
  install(FILES
    "${CMAKE_SOURCE_DIR}/packaging/linux/desktop/mydock.1"
    DESTINATION "${CMAKE_INSTALL_MANDIR}/man1"
  )
  install(FILES
    "${CMAKE_SOURCE_DIR}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/mydock"
  )
endif()
