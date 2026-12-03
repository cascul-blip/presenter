cmake_minimum_required(VERSION 3.21)
project(presenter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 Multimedia)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(Qt6 REQUIRED COMPONENTS DBus)
  set(picker_sources src/portalfilepicker.cpp src/portalfilepicker.h)
  set(picker_libraries Qt6::DBus)
else()
  find_package(Qt6 REQUIRED COMPONENTS Widgets)
  set(picker_sources src/nativefilepicker.cpp src/nativefilepicker.h)
  set(picker_libraries Qt6::Widgets)
endif()

add_library(presenter_core STATIC
  src/backend.cpp src/backend.h src/backendexport.cpp
  src/projectstore.cpp src/projectstore.h
  src/timeline.cpp src/timeline.h
  src/previewplayback.cpp src/previewplayback.h
  src/filepicker.h
  src/mediaprocessrunner.cpp src/mediaprocessrunner.h src/videoexport.cpp
  src/theme.cpp src/theme.h
  src/translator.cpp src/translator.h
  ${picker_sources})
target_include_directories(presenter_core PUBLIC src)
target_link_libraries(presenter_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia ${picker_libraries})
if(MSVC)
  target_compile_options(presenter_core PUBLIC /W4 /utf-8)
else()
  target_compile_options(presenter_core PUBLIC -Wall -Wextra)
endif()

add_executable(presenter src/main.cpp src/resources.qrc)
target_link_libraries(presenter PRIVATE presenter_core)

include(CTest)
option(PRESENTER_FAIL_ON_TEST_SKIP "Fail CTest when a Qt test is skipped" OFF)
if(BUILD_TESTING)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  # The tests load the real Main.qml, so they carry the resources too.
  add_executable(presenter_tests tests/presenter_tests.cpp src/resources.qrc)
  target_link_libraries(presenter_tests PRIVATE presenter_core Qt6::Test)
  add_test(NAME presenter_tests COMMAND presenter_tests -o -,txt)
  set_tests_properties(presenter_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
  add_executable(presenter_export_tests tests/presenter_export_tests.cpp)
  target_link_libraries(presenter_export_tests PRIVATE presenter_core Qt6::Test)
  add_test(NAME presenter_export_tests COMMAND presenter_export_tests -o -,txt)
  set_tests_properties(presenter_export_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  if(PRESENTER_FAIL_ON_TEST_SKIP)
    set_tests_properties(presenter_tests presenter_export_tests PROPERTIES FAIL_REGULAR_EXPRESSION "SKIP +:")
  endif()
endif()

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS presenter RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  install(FILES share/presenter.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES share/presenter.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
endif()
install(FILES licenses/omacut.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/presenter)
