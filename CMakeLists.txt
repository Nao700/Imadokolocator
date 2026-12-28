cmake_minimum_required(VERSION 3.16)
project(imadoko_locator VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_options(/W4 /utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
  # Static runtime: the app runs without the Visual C++ redistributable.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
  add_compile_options(-Wall -Wextra)
  if(MINGW)
    add_link_options(-static)
  endif()
endif()

add_library(imdk STATIC
  core/src/casic.cpp core/src/geo.cpp core/src/l1s.cpp core/src/l1s_areas.cpp core/src/l1s_map.cpp core/src/l1s_match.cpp
  core/src/l1s_tables.cpp core/src/lan_link.cpp core/src/muni.cpp core/src/nmea.cpp core/src/operating_place.cpp core/src/parks.cpp core/src/polygons.cpp
  core/src/sha256.cpp core/src/source.cpp core/src/spot_files.cpp core/src/spots.cpp core/src/ubx.cpp core/src/wsjtx.cpp)
target_include_directories(imdk PUBLIC core/include)

# The library of the Android app; IMDK_JNI makes it for the tests on the PC.
option(IMDK_JNI "Build the JNI library for this PC" OFF)
if(ANDROID OR IMDK_JNI)
  set_target_properties(imdk PROPERTIES POSITION_INDEPENDENT_CODE ON)
  add_subdirectory(apps/android/app/src/main/cpp)
endif()
if(ANDROID)
  return()
endif()

add_executable(imdk_lookup tools/cli/imdk_lookup.cpp)
target_link_libraries(imdk_lookup PRIVATE imdk)
add_executable(imdk_l1s tools/cli/imdk_l1s.cpp)
target_link_libraries(imdk_l1s PRIVATE imdk)
add_executable(imdk_spots tools/cli/imdk_spots.cpp)
target_link_libraries(imdk_spots PRIVATE imdk)

if(WIN32)
  add_subdirectory(apps/windows)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(test_core tests/core/test_core.cpp apps/cardputer/src/alert_log.cpp)
  target_link_libraries(test_core PRIVATE imdk)
  target_include_directories(test_core PRIVATE core/src apps/cardputer/src)
  add_test(NAME core COMMAND test_core ${CMAKE_SOURCE_DIR}/data/l1s_map.bin)
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME matches_python COMMAND ${Python3_EXECUTABLE}
      ${CMAKE_SOURCE_DIR}/tests/core/compare_with_python.py $<TARGET_FILE:imdk_lookup>)
    add_test(NAME l1s_messages COMMAND ${Python3_EXECUTABLE}
      ${CMAKE_SOURCE_DIR}/tests/core/check_l1s.py $<TARGET_FILE:imdk_l1s>)
    add_test(NAME spot_lists COMMAND ${Python3_EXECUTABLE}
      ${CMAKE_SOURCE_DIR}/tests/core/check_spots.py $<TARGET_FILE:imdk_spots>)
    set_tests_properties(matches_python l1s_messages spot_lists PROPERTIES ENVIRONMENT "PYTHONUTF8=1")
  endif()
endif()

# The screens of the Cardputer version on this PC (needs SDL2, which M5GFX uses there).
set(IMDK_M5GFX "" CACHE PATH "Folder of the M5GFX library, to draw the screens of the Cardputer version")
if(IMDK_M5GFX)
  file(GLOB_RECURSE m5gfx_sources ${IMDK_M5GFX}/src/lgfx/Fonts/*.c ${IMDK_M5GFX}/src/lgfx/utility/*.c)
  add_library(m5gfx STATIC ${m5gfx_sources} ${IMDK_M5GFX}/src/M5GFX.cpp
    ${IMDK_M5GFX}/src/lgfx/v1/lgfx_v1.cpp ${IMDK_M5GFX}/src/lgfx/v1/lgfx_v1_panel.cpp
    ${IMDK_M5GFX}/src/lgfx/v1/lgfx_v1_touch.cpp ${IMDK_M5GFX}/src/lgfx/v1/lgfx_v1_platforms.cpp
    ${IMDK_M5GFX}/src/lgfx/v1/LGFXBase.cpp ${IMDK_M5GFX}/src/lgfx/v1/lgfx_fonts.cpp)
  target_compile_options(m5gfx PRIVATE -w)
  target_include_directories(m5gfx SYSTEM PUBLIC ${IMDK_M5GFX}/src /usr/include/SDL2)
  find_package(Threads REQUIRED)
  target_link_libraries(m5gfx PUBLIC SDL2 Threads::Threads)
  add_executable(ui_shots tests/cardputer/ui_shots.cpp apps/cardputer/src/ui.cpp apps/cardputer/src/places.cpp
    apps/cardputer/src/alert_log.cpp)
  target_include_directories(ui_shots PRIVATE apps/cardputer/src)
  target_compile_definitions(ui_shots PRIVATE APP_VERSION="${PROJECT_VERSION}")
  target_link_libraries(ui_shots PRIVATE imdk m5gfx)
endif()
