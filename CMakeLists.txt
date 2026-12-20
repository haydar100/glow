cmake_minimum_required(VERSION 3.21)
project(glow LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Widgets is for the Windows tray icon and its menu.
find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 Widgets Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB glow_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM glow_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(glow_core STATIC ${glow_sources})
target_include_directories(glow_core PUBLIC src)
target_link_libraries(glow_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Widgets)
if(MSVC)
  # The sources are UTF-8, and MSVC otherwise reads them in the system's code page.
  target_compile_options(glow_core PUBLIC /W4 /utf-8 /permissive-)
  target_compile_definitions(glow_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
else()
  target_compile_options(glow_core PUBLIC -Wall -Wextra)
endif()

# On Windows a GUI program (no console window behind it) with the icon
# compiled in; its commands borrow the terminal's console (see main.cpp).
if(WIN32)
  add_executable(glow WIN32 src/main.cpp src/resources.qrc share/glow.rc)
else()
  add_executable(glow src/main.cpp src/resources.qrc)
endif()
target_link_libraries(glow PRIVATE glow_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(glow_tests tests/glow_tests.cpp src/resources.qrc)
target_link_libraries(glow_tests PRIVATE glow_core Qt6::Test)
add_test(NAME glow_tests COMMAND glow_tests)
set_tests_properties(glow_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
if(WIN32)
  # A folder to zip: glow.exe at the top, and windeployqt puts Qt beside it.
  install(TARGETS glow RUNTIME DESTINATION .)
  install(FILES LICENSE README.md DESTINATION .)
  return()
endif()
install(TARGETS glow RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/glow.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/glow.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/glow)
