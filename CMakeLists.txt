cmake_minimum_required(VERSION 3.15)
project(VehicleSave CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(VehicleSave SHARED
  src/dllmain.cpp
  src/script_main.cpp
  src/vehicle_service.cpp
  src/vehicle_store.cpp
  src/ui.cpp
  src/util.cpp
  src/log.cpp
  # imgui
  vendor/imgui/imgui.cpp
  vendor/imgui/imgui_draw.cpp
  vendor/imgui/imgui_tables.cpp
  vendor/imgui/imgui_widgets.cpp
  vendor/imgui/backends/imgui_impl_dx11.cpp
  vendor/imgui/backends/imgui_impl_win32.cpp
)

target_include_directories(VehicleSave PRIVATE
  src
  vendor
  vendor/imgui
  vendor/imgui/backends
  vendor/shv_sdk/inc
)

target_sources(VehicleSave PRIVATE
  src/snapshot_json.cpp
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
  d3d11
  dxgi
)

set_target_properties(VehicleSave PROPERTIES
  PREFIX ""
  SUFFIX ".asi"
)
