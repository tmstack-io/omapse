cmake_minimum_required(VERSION 3.21)
project(omapse LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Concurrent Core Gui Network Qml Quick QuickControls2 DBus Test)
find_package(PkgConfig REQUIRED)
pkg_check_modules(XKBCOMMON REQUIRED IMPORTED_TARGET xkbcommon)

# main.cpp以外のすべて。アプリとテストで共有するので、各ソースのコンパイルは
# 1回で済み、src/にファイルを足してもここを書き換えなくてよい。
file(GLOB omapse_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omapse_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(omapse_core STATIC ${omapse_sources})
target_include_directories(omapse_core PUBLIC src)
target_link_libraries(omapse_core PUBLIC
  Qt6::Concurrent Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
  PkgConfig::XKBCOMMON)
target_compile_options(omapse_core PUBLIC -Wall -Wextra)

add_executable(omapse src/main.cpp src/resources.qrc)
target_link_libraries(omapse PRIVATE omapse_core)

# テストは実際のMain.qmlを読み込むので、リソースも持たせる。
enable_testing()
add_executable(omapse_tests tests/omapse_tests.cpp src/resources.qrc)
target_link_libraries(omapse_tests PRIVATE omapse_core Qt6::Test)
add_test(NAME omapse_tests COMMAND omapse_tests)
set_tests_properties(omapse_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local`で入れると、ランチャーにアプリが出る。
include(GNUInstallDirs)
install(TARGETS omapse RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/omapse.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/omapse.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omapse)
# udevは/usr/libか/etcのルールしか読まないので、~/.localへ入れたときはREADMEの手順で/etcに置く。
install(FILES share/70-omapse.rules DESTINATION lib/udev/rules.d)
