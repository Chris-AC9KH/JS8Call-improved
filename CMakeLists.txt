cmake_minimum_required(VERSION 3.20)
project(JS8Net VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(JS8Core)

find_package(PkgConfig REQUIRED)
pkg_check_modules(HAMLIB REQUIRED IMPORTED_TARGET hamlib)

add_library(js8bridge SHARED
  bridge/src/js8bridge.cpp
  bridge/src/miniaudio_backend.cpp
  bridge/src/hamlib_backend.cpp
)

target_include_directories(js8bridge
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/bridge/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/bridge/src ${CMAKE_CURRENT_SOURCE_DIR}/bridge/third_party
)

target_link_libraries(js8bridge PRIVATE js8core::js8core PkgConfig::HAMLIB)

if(APPLE)
  target_link_libraries(js8bridge PRIVATE
    "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
elseif(UNIX)
  target_link_libraries(js8bridge PRIVATE dl m pthread)
endif()

set_target_properties(js8bridge PROPERTIES
  OUTPUT_NAME "js8bridge"
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON
)
