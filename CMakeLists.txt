cmake_minimum_required(VERSION 3.15)
project(VehicleSave CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(VehicleSave SHARED
  src/dllmain.cpp
  src/script_main.cpp
  src/native_menu.cpp
  src/vehicle_service.cpp
  src/vehicle_store.cpp
  src/util.cpp
  src/log.cpp
  src/snapshot_json.cpp
)

target_include_directories(VehicleSave PRIVATE
  src
  vendor
  vendor/shv_sdk/inc
)

target_compile_definitions(VehicleSave PRIVATE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  _CRT_SECURE_NO_WARNINGS
  $<$<CONFIG:Release>:NDEBUG>
)

target_compile_options(VehicleSave PRIVATE /utf-8)

target_link_libraries(VehicleSave PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/vendor/shv_sdk/lib/ScriptHookV.lib
)

set_target_properties(VehicleSave PROPERTIES
  PREFIX ""
  SUFFIX ".asi"
)
