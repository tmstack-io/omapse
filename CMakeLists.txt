cmake_minimum_required(VERSION 3.21)
project(razermap LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Concurrent Core Gui Network Qml Quick QuickControls2 DBus Test)

# main.cpp以外のすべて。アプリとテストで共有するので、各ソースのコンパイルは
# 1回で済み、src/にファイルを足してもここを書き換えなくてよい。
file(GLOB razermap_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM razermap_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(razermap_core STATIC ${razermap_sources})
target_include_directories(razermap_core PUBLIC src)
target_link_libraries(razermap_core PUBLIC
  Qt6::Concurrent Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(razermap_core PUBLIC -Wall -Wextra)

add_executable(razermap src/main.cpp src/resources.qrc)
target_link_libraries(razermap PRIVATE razermap_core)

# テストは実際のMain.qmlを読み込むので、リソースも持たせる。
enable_testing()
add_executable(razermap_tests tests/razermap_tests.cpp src/resources.qrc)
target_link_libraries(razermap_tests PRIVATE razermap_core Qt6::Test)
add_test(NAME razermap_tests COMMAND razermap_tests)
set_tests_properties(razermap_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local`で、パッケージにする前でも
# ランチャーにアプリが出る。パッケージは同じファイルを/usrの下に入れる。
include(GNUInstallDirs)
install(TARGETS razermap RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/razermap.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/razermap.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/razermap)
# udevは/usr/libか/etcのルールしか読まないので、~/.localへ入れたときはREADMEの手順で/etcに置く。
install(FILES share/70-razermap.rules DESTINATION lib/udev/rules.d)
