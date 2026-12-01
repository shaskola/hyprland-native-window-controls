cmake_minimum_required(VERSION 3.27)

project(hyprland-native-window-controls
  DESCRIPTION "Let floating apps drive maximize, restore and minimize from their own buttons"
  VERSION 0.1.0
  LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)

add_library(native-window-controls SHARED main.cpp)
set_target_properties(native-window-controls PROPERTIES PREFIX "")
target_compile_options(native-window-controls PRIVATE -fno-gnu-unique)

find_package(PkgConfig REQUIRED)
pkg_check_modules(deps REQUIRED IMPORTED_TARGET
  hyprland
  libdrm
  libinput
  libudev
  pixman-1
  wayland-server
  xkbcommon
)
target_link_libraries(native-window-controls PRIVATE PkgConfig::deps)

install(TARGETS native-window-controls LIBRARY DESTINATION lib/hyprland-native-window-controls)
