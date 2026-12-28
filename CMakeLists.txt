cmake_minimum_required(VERSION 3.21)
project(pomo LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 Test)
if(NOT WIN32)
  find_package(Qt6 REQUIRED COMPONENTS DBus)
endif()

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB pomo_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM pomo_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(pomo_core STATIC ${pomo_sources})
target_include_directories(pomo_core PUBLIC src)
target_link_libraries(pomo_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2)
if(WIN32)
  target_link_libraries(pomo_core PUBLIC winmm)
else()
  target_link_libraries(pomo_core PUBLIC Qt6::DBus)
endif()
if(MSVC)
  target_compile_options(pomo_core PUBLIC /W4)
else()
  target_compile_options(pomo_core PUBLIC -Wall -Wextra)
endif()

add_executable(pomo src/main.cpp src/resources.qrc)
target_link_libraries(pomo PRIVATE pomo_core)
if(WIN32)
  target_sources(pomo PRIVATE share/pomo.rc) # its icon and name
  set_target_properties(pomo PROPERTIES WIN32_EXECUTABLE ON) # no console window
endif()

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(pomo_tests tests/pomo_tests.cpp src/resources.qrc)
target_link_libraries(pomo_tests PRIVATE pomo_core Qt6::Test)
if(WIN32)
  # Windows can't run the shell scripts the tests stand in for other programs
  # with, so there they copy this one instead.
  add_executable(pomo_fake_program tests/fake_program.cpp)
  add_dependencies(pomo_tests pomo_fake_program)
  target_compile_definitions(pomo_tests PRIVATE FAKE_PROGRAM="$<TARGET_FILE:pomo_fake_program>")
endif()
add_test(NAME pomo_tests COMMAND pomo_tests)
set_tests_properties(pomo_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

if(WIN32)
  # One folder with Pomo and everything it needs, to run from anywhere:
  # `cpack -C Release` in build/ zips it.
  install(TARGETS pomo RUNTIME DESTINATION .)
  install(FILES LICENSE DESTINATION .)
  install(CODE "
    execute_process(
      COMMAND \"$<TARGET_FILE:Qt6::windeployqt>\" --qmldir \"${CMAKE_SOURCE_DIR}/src\"
        --no-translations --no-opengl-sw --no-compiler-runtime
        \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/pomo.exe\"
      COMMAND_ERROR_IS_FATAL ANY)")
  # The C++ runtime too, so there is nothing to install first.
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
  include(InstallRequiredSystemLibraries)

  set(CPACK_GENERATOR ZIP)
  set(CPACK_PACKAGE_VERSION 0.1.0)
  set(CPACK_PACKAGE_FILE_NAME pomo-${CPACK_PACKAGE_VERSION}-windows-x64)
  include(CPack)
else()
  # `cmake --install build --prefix ~/.local` puts the app in the launcher
  # before it is packaged; a package installs the same files under /usr.
  include(GNUInstallDirs)
  install(TARGETS pomo RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES share/pomo.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES share/pomo.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
  install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/pomo)
endif()
