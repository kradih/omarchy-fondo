cmake_minimum_required(VERSION 3.21)
project(fondo LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Qml Quick QuickControls2 DBus Test Multimedia Concurrent)
find_package(LayerShellQt 6.6 QUIET)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
find_library(YUV yuv REQUIRED)
find_library(TURBOJPEG turbojpeg REQUIRED)
include(deps.cmake)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB fondo_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM fondo_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(fondo_core STATIC ${fondo_sources})
target_include_directories(fondo_core PUBLIC src)
target_link_libraries(fondo_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
  Qt6::Multimedia Qt6::Concurrent ort ncnn PkgConfig::PIPEWIRE ${YUV} ${TURBOJPEG})
if(TARGET LayerShellQt::Interface)
  target_link_libraries(fondo_core PRIVATE LayerShellQt::Interface)
  target_compile_definitions(fondo_core PRIVATE HAVE_LAYER_SHELL)
endif()
qt_add_resources(fondo_core model PREFIX "/" FILES "${model}" "${CMAKE_BINARY_DIR}/gpu.param" "${base}.bin")
target_compile_options(fondo_core PUBLIC -Wall -Wextra)

add_executable(fondo src/main.cpp src/resources.qrc)
target_link_libraries(fondo PRIVATE fondo_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(fondo_tests tests/fondo_tests.cpp src/resources.qrc)
target_link_libraries(fondo_tests PRIVATE fondo_core Qt6::Test)
add_test(NAME fondo_tests COMMAND fondo_tests)
set_tests_properties(fondo_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS fondo RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/fondo.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/fondo.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/fondo)

set_target_properties(fondo PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}/fondo")
install(FILES "${ort_dir}/lib/libonnxruntime.so.1.22.0" DESTINATION ${CMAKE_INSTALL_LIBDIR}/fondo RENAME libonnxruntime.so.1)
install(FILES "${ort_dir}/LICENSE" "${ort_dir}/ThirdPartyNotices.txt" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/fondo/onnxruntime)
install(FILES share/Apache-2.0.txt share/NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/fondo)

# Public domain NASA portrait for offscreen tests and demo mode.
fetch_verified(astronaut.png "https://raw.githubusercontent.com/scikit-image/scikit-image/v0.24.0/skimage/data/astronaut.png"
  88431cd9653ccd539741b555fb0a46b61558b301d4110412b5bc28b5e3ea6cb5)
target_compile_definitions(fondo_tests PRIVATE PORTRAIT="${CMAKE_BINARY_DIR}/astronaut.png")
install(FILES "${ncnn_dir}/lib/libncnn.so.1.0.20260526" DESTINATION ${CMAKE_INSTALL_LIBDIR}/fondo RENAME libncnn.so.1)
install(FILES share/ncnn-LICENSE.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/fondo)

# Opt in explicitly. The default tests never open a physical camera.
add_executable(fondo_cameras EXCLUDE_FROM_ALL tests/cameras.cpp)
target_link_libraries(fondo_cameras PRIVATE fondo_core Qt6::Test)

install(FILES "${studio}.param" "${studio}.bin" DESTINATION ${CMAKE_INSTALL_DATADIR}/fondo)
install(FILES "${CMAKE_BINARY_DIR}/rvm-LICENSE.txt" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/fondo)
