cmake_minimum_required(VERSION 3.24)
project(rbx_esp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(BUILD_TESTS "Build the portable core test" ON)

# Portable core test (any OS, no Windows headers).
if(BUILD_TESTS)
  add_executable(test_core tests/test_core.cpp)
  target_include_directories(test_core PRIVATE include)
  add_executable(test_aim tests/test_aim.cpp)
  target_include_directories(test_aim PRIVATE include)
  add_custom_target(run_tests COMMAND test_core COMMAND test_aim DEPENDS test_core test_aim)
endif()

if(WIN32)
  include(FetchContent)
  FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.5)
  FetchContent_MakeAvailable(imgui)

  add_library(imgui_lib STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp)
  target_include_directories(imgui_lib PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)

  add_executable(rbx-esp src/main.cpp src/overlay.cpp)
  target_include_directories(rbx-esp PRIVATE include src)
  target_compile_definitions(rbx-esp PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(rbx-esp PRIVATE imgui_lib d3d11 dxgi dwmapi)
  # input.hpp uses SendInput/GetForegroundWindow directly (no extra import libs needed beyond User32,
  # which is linked by default on Windows).
endif()
