cmake_minimum_required(VERSION 3.21)
project(Keyrondo VERSION 3.4.1 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui GuiPrivate Widgets Network Test)

# where "Check for updates" looks: a GitHub repository ("owner/repo"), the address of a latest.json, or a folder
set(EG_UPDATE_SOURCE "Emmanuel-grams/keyrondo" CACHE STRING "Default update source")

configure_file(src/version.h.in "${CMAKE_BINARY_DIR}/generated/version.h" @ONLY)
configure_file(src/app.rc.in "${CMAKE_BINARY_DIR}/generated/app.rc" @ONLY)
configure_file(assets/keyrondo.ico "${CMAKE_BINARY_DIR}/generated/keyrondo.ico" COPYONLY)

file(GLOB AUTO_SOURCES CONFIGURE_DEPENDS src/auto/*.cpp src/auto/*.h)
file(GLOB ASSIST_SOURCES CONFIGURE_DEPENDS src/assist/*.cpp src/assist/*.h)
add_library(egcore STATIC ${AUTO_SOURCES} ${ASSIST_SOURCES}
  src/core/keys.cpp src/core/expr.cpp src/core/model.cpp src/core/model.h src/core/schema.cpp
  src/core/defs.cpp src/core/defs_input.cpp src/core/defs_flow.cpp src/core/defs_desktop.cpp
  src/core/defs_conditions.cpp src/core/defs_triggers.cpp src/core/gesture.cpp src/core/gesture.h src/core/device.cpp src/core/device.h src/core/pad.cpp src/core/pad.h src/core/fast.cpp src/core/frames.cpp src/core/frames.h src/core/interchange.cpp src/core/updater.cpp src/core/updater.h src/core/signing.cpp src/core/signing.h
  src/engine/clock.cpp src/engine/output.cpp src/engine/winutil.cpp src/engine/screen.cpp src/engine/ocr.cpp
  src/engine/run.cpp src/engine/hook.cpp src/engine/midi.cpp src/engine/midi.h src/engine/engine.cpp src/engine/engine.h
  src/engine/speedtest.cpp src/engine/speedtest.h src/engine/gameprobe.cpp src/engine/gametest.cpp src/engine/gametest.h src/engine/framewatch.cpp src/engine/framewatch.h src/engine/presenttrace.cpp src/engine/presenttrace.h src/engine/frametap.h src/engine/takeover.cpp src/engine/takeover.h src/engine/devices.cpp src/engine/devices.h src/engine/padreader.cpp src/engine/padreader.h src/engine/keystats.cpp src/engine/keystats.h src/engine/monitors.cpp src/engine/monitors.h src/engine/recorder.cpp src/engine/recorder.h src/engine/assistant.cpp src/engine/assistant.h src/engine/assistlive.h src/engine/compat.cpp src/engine/compat.h src/engine/voice.cpp src/engine/voice.h src/engine/framecap.cpp src/engine/framecap.h)
target_include_directories(egcore PUBLIC src "${CMAKE_BINARY_DIR}/generated")
target_compile_definitions(egcore PUBLIC UNICODE _UNICODE NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00 _USE_MATH_DEFINES QT_NO_CAST_TO_ASCII)
target_link_libraries(egcore PUBLIC Qt6::Core Qt6::Gui Qt6::Network
  user32 gdi32 dwmapi ole32 oleaut32 uuid shell32 advapi32 wtsapi32 powrprof winmm sapi hid cfgmgr32 winspool bcrypt)
target_compile_options(egcore PUBLIC -Wall -Wextra)
# looking for pictures on the screen is the only heavy number crunching
set_source_files_properties(src/engine/screen.cpp PROPERTIES COMPILE_OPTIONS "-O3")

if(EXISTS "${CMAKE_SOURCE_DIR}/src/main.cpp")
  file(GLOB UI_SOURCES CONFIGURE_DEPENDS src/ui/*.cpp src/ui/*.h)
  add_library(egui STATIC ${UI_SOURCES})
  # GuiPrivate: the main window's own title bar asks Windows for the caption's room (QWindowsWindow::setCustomMargins)
  target_link_libraries(egui PUBLIC egcore Qt6::Widgets Qt6::GuiPrivate)
  # EG Tessel, the EG apps' own typeface, under the SIL Open Font License 1.1 (assets/fonts/OFL.txt). The weights Keyrondo
  # uses (static, hinted) go into the program as they are, uncompressed so that they're read in place at the start; the
  # licence goes with them (Credits) and beside the program (build.ps1).
  set(EG_FONT_FILES)
  foreach(style Light Regular Italic SemiBold Bold)
    list(APPEND EG_FONT_FILES EGTessel-${style}.ttf)
  endforeach()
  list(APPEND EG_FONT_FILES OFL.txt)
  # they come from the font project beside this one: say so when it has another build of them
  get_filename_component(EG_FONT_PROJECT "${CMAKE_SOURCE_DIR}/../EG font family/fonts/EG-Tessel" ABSOLUTE)
  foreach(f ${EG_FONT_FILES})
    set(theirs "${EG_FONT_PROJECT}/TTF/${f}")
    if(f STREQUAL "OFL.txt")
      set(theirs "${EG_FONT_PROJECT}/${f}")
    endif()
    if(EXISTS "${theirs}")
      file(SHA256 "${theirs}" a)
      file(SHA256 "${CMAKE_SOURCE_DIR}/assets/fonts/${f}" b)
      if(NOT a STREQUAL b)
        message(WARNING "${f} in the font project isn't the one in assets/fonts: copy it over to ship the new one")
      endif()
    endif()
  endforeach()
  list(TRANSFORM EG_FONT_FILES PREPEND assets/fonts/)
  qt_add_resources(egui "fonts" PREFIX "/fonts" BASE assets/fonts OPTIONS --no-compress FILES ${EG_FONT_FILES})
  # check marks and arrows of the style sheet, at 100 % and 200 % (Freepad's)
  qt_add_resources(egui "uiimages" PREFIX "/ui" BASE src/ui/images FILES
    src/ui/images/check-dark.png src/ui/images/check-dark@2x.png src/ui/images/check-light.png src/ui/images/check-light@2x.png
    src/ui/images/down-dark.png src/ui/images/down-dark@2x.png src/ui/images/down-light.png src/ui/images/down-light@2x.png
    src/ui/images/left-dark.png src/ui/images/left-dark@2x.png src/ui/images/left-light.png src/ui/images/left-light@2x.png
    src/ui/images/right-dark.png src/ui/images/right-dark@2x.png src/ui/images/right-light.png src/ui/images/right-light@2x.png)
  # on its own, without include folders: windres can't take paths with spaces in them
  add_library(egrc OBJECT "${CMAKE_BINARY_DIR}/generated/app.rc")
  set_target_properties(egrc PROPERTIES AUTOMOC OFF LINKER_LANGUAGE CXX)
  add_executable(Keyrondo WIN32 src/main.cpp $<TARGET_OBJECTS:egrc>)
  target_link_libraries(Keyrondo PRIVATE egui)
  target_link_options(Keyrondo PRIVATE -s)
endif()

enable_testing()
add_executable(egtests tests/tests.cpp)
target_link_libraries(egtests PRIVATE egcore Qt6::Test)
if(TARGET egui)
  target_link_libraries(egtests PRIVATE egui)
endif()
add_test(NAME egtests COMMAND egtests)

if(TARGET egui)
  add_executable(egshots tests/shots.cpp)
  target_link_libraries(egshots PRIVATE egui Qt6::Test)
endif()

# Assistance: its filters with made-up input and a clock of their own, and the engine with a fake output
# the release key: makes one, signs latest.json for release.ps1, checks a signature (README: Releasing)
add_executable(egsign tools/egsign.cpp src/core/signing.cpp src/core/signing.h)
target_include_directories(egsign PRIVATE src)
target_compile_definitions(egsign PRIVATE UNICODE _UNICODE NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00 QT_NO_CAST_TO_ASCII)
target_link_libraries(egsign PRIVATE Qt6::Core bcrypt)
target_compile_options(egsign PRIVATE -Wall -Wextra)
# draws in a window off the screen and says how fast: for the frame rate limit test
add_executable(egfps tests/fpsprobe.cpp)
target_link_libraries(egfps PRIVATE d3d11)
add_dependencies(egtests egfps)

add_executable(egassist tests/assist.cpp)
target_link_libraries(egassist PRIVATE egcore Qt6::Test)
if(TARGET egui)
  target_link_libraries(egassist PRIVATE egui)
endif()
add_test(NAME egassist COMMAND egassist)

add_executable(egbench EXCLUDE_FROM_ALL tests/bench.cpp)
target_link_libraries(egbench PRIVATE egcore)

# the Automation side with real programs: Excel, Word, a browser, scripts; only on files of its own
add_executable(egauto EXCLUDE_FROM_ALL tests/auto.cpp)
target_link_libraries(egauto PRIVATE egcore Qt6::Test)
if(TARGET egui)
  target_link_libraries(egauto PRIVATE egui)
endif()
add_executable(eglist EXCLUDE_FROM_ALL tests/listdefs.cpp)
target_link_libraries(eglist PRIVATE egcore)
if(TARGET egui)
  add_executable(egfilm EXCLUDE_FROM_ALL tests/film.cpp)
  target_link_libraries(egfilm PRIVATE egui Qt6::Test)
  # with a real window in front and real hooks, for a few seconds: what nothing else can show
  add_executable(eglive EXCLUDE_FROM_ALL tests/live.cpp)
  target_link_libraries(eglive PRIVATE egui Qt6::Test)
endif()
