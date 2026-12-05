cmake_minimum_required(VERSION 3.21)
project(omacast VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 Multimedia Svg DBus Concurrent Test)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse)
pkg_check_modules(SPEEXDSP REQUIRED IMPORTED_TARGET speexdsp)
pkg_check_modules(RNNOISE REQUIRED IMPORTED_TARGET rnnoise)

find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

set(PROTOCOL_DIR "${CMAKE_CURRENT_BINARY_DIR}/protocols")
file(MAKE_DIRECTORY "${PROTOCOL_DIR}")

set(WAYLAND_PROTOCOLS
  wlr-screencopy-unstable-v1
  wlr-foreign-toplevel-management-unstable-v1
  hyprland-toplevel-export-v1
  xdg-output-unstable-v1
)

set(PROTOCOL_SOURCES)
set(PROTOCOL_HEADERS)
foreach(proto ${WAYLAND_PROTOCOLS})
  set(xml "${CMAKE_CURRENT_SOURCE_DIR}/protocols/${proto}.xml")
  set(hdr "${PROTOCOL_DIR}/${proto}-client-protocol.h")
  set(src "${PROTOCOL_DIR}/${proto}-protocol.c")
  add_custom_command(
    OUTPUT "${hdr}"
    COMMAND "${WAYLAND_SCANNER}" client-header "${xml}" "${hdr}"
    DEPENDS "${xml}"
    COMMENT "Generating Wayland client header for ${proto}"
    VERBATIM
  )
  add_custom_command(
    OUTPUT "${src}"
    COMMAND "${WAYLAND_SCANNER}" private-code "${xml}" "${src}"
    DEPENDS "${xml}" "${hdr}"
    COMMENT "Generating Wayland private code for ${proto}"
    VERBATIM
  )
  list(APPEND PROTOCOL_SOURCES "${src}")
  list(APPEND PROTOCOL_HEADERS "${hdr}")
endforeach()

add_library(omacast_protocols STATIC ${PROTOCOL_SOURCES} ${PROTOCOL_HEADERS})
target_include_directories(omacast_protocols PUBLIC "${PROTOCOL_DIR}")
target_link_libraries(omacast_protocols PUBLIC PkgConfig::WAYLAND_CLIENT)
target_compile_options(omacast_protocols PRIVATE -Wno-unused-parameter)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB omacast_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omacast_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(omacast_core STATIC ${omacast_sources})
target_include_directories(omacast_core PUBLIC src "${PROTOCOL_DIR}")
target_link_libraries(omacast_core PUBLIC
  omacast_protocols
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2
  Qt6::Multimedia Qt6::Svg Qt6::DBus Qt6::Concurrent
  PkgConfig::WAYLAND_CLIENT PkgConfig::PULSE PkgConfig::SPEEXDSP PkgConfig::RNNOISE)
target_compile_options(omacast_core PUBLIC -Wall -Wextra)

add_executable(omacast src/main.cpp src/resources.qrc)
target_link_libraries(omacast PRIVATE omacast_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(omacast_tests tests/omacast_tests.cpp src/resources.qrc)
target_link_libraries(omacast_tests PRIVATE omacast_core Qt6::Test)
add_test(NAME omacast_tests COMMAND omacast_tests)
set_tests_properties(omacast_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS omacast RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/omacast.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/omacast.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omacast)
