cmake_minimum_required(VERSION 3.24)
project(cs2wall LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT MSVC)
  message(FATAL_ERROR "cs2wall targets MSVC (Windows 11, x64).")
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

FetchContent_Declare(glm   GIT_REPOSITORY https://github.com/g-truc/glm.git      GIT_TAG 1.0.1   GIT_SHALLOW TRUE)
FetchContent_Declare(json  GIT_REPOSITORY https://github.com/nlohmann/json.git   GIT_TAG v3.11.3 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git   GIT_TAG v1.91.9 GIT_SHALLOW TRUE)
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(GLM_BUILD_TESTS OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(glm json imgui)

# Dear ImGui has no CMake project: build the core + Win32/DX11 backends ourselves.
add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(imgui PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)

# Pure math: no Win32, no D3D. Shared by the app and the tests.
add_library(cs2wall_math STATIC src/math/WorldToScreen.cpp src/aim/AimMath.cpp src/aim/AimConfig.cpp
  src/aim/Humanizer.cpp src/aim/TargetSelector.cpp src/aim/Calibration.cpp src/entities/EntityFilter.cpp)
target_include_directories(cs2wall_math PUBLIC src)
target_link_libraries(cs2wall_math PUBLIC glm::glm)

add_executable(cs2wall
  src/main.cpp
  src/core/Log.cpp
  src/core/EntityBuffer.cpp
  src/core/FrameTiming.cpp
  src/config/Config.cpp
  src/cs2/Offsets.cpp
  src/cs2/Process.cpp
  src/cs2/Cs2Reader.cpp
  src/cs2/Diagnose.cpp
  src/cs2/AimProbe.cpp
  src/aim/AimController.cpp
  src/entities/EntityManager.cpp
  src/overlay/OverlayWindow.cpp
  src/overlay/D3D11Context.cpp
  src/overlay/EspRenderer.cpp
  src/overlay/AimOverlay.cpp
  src/ui/AimPanel.cpp
  src/ui/MenuPanel.cpp
  src/ui/ImGuiLayer.cpp)
target_include_directories(cs2wall PRIVATE src)
target_link_libraries(cs2wall PRIVATE cs2wall_math cs2wall_aimcore imgui nlohmann_json::nlohmann_json d3d11 dxgi dwmapi)
target_compile_definitions(cs2wall PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)

foreach(t cs2wall cs2wall_math)
  target_compile_options(${t} PRIVATE /W4 /permissive- /utf-8 /EHsc)
endforeach()

# offsets/ (cs2-dumper output + layout file) and config/ sit next to the exe.
add_custom_command(TARGET cs2wall POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/offsets $<TARGET_FILE_DIR:cs2wall>/offsets
  COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:cs2wall>/config)

enable_testing()
add_executable(test_worldtoscreen tests/test_worldtoscreen.cpp)
target_link_libraries(test_worldtoscreen PRIVATE cs2wall_math)
target_compile_options(test_worldtoscreen PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME worldtoscreen COMMAND test_worldtoscreen)

add_executable(test_aimmath tests/test_aimmath.cpp)
target_link_libraries(test_aimmath PRIVATE cs2wall_math)
target_compile_options(test_aimmath PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME aimmath COMMAND test_aimmath)

add_executable(test_humanizer tests/test_humanizer.cpp)
target_link_libraries(test_humanizer PRIVATE cs2wall_math)
target_compile_options(test_humanizer PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME humanizer COMMAND test_humanizer)

add_executable(test_targetselector tests/test_targetselector.cpp)
target_link_libraries(test_targetselector PRIVATE cs2wall_math)
target_compile_options(test_targetselector PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME targetselector COMMAND test_targetselector)

# InputSender is compiled into the test so it can run against a fake sink (no real mouse input).
add_executable(test_inputsender tests/test_inputsender.cpp src/aim/InputSender.cpp)
target_include_directories(test_inputsender PRIVATE src)
target_link_libraries(test_inputsender PRIVATE cs2wall_math)
target_compile_definitions(test_inputsender PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(test_inputsender PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME inputsender COMMAND test_inputsender)

# AimCore (decision loop) + InputSender, tested against a simulated game with latency.
add_library(cs2wall_aimcore STATIC src/aim/AimCore.cpp src/aim/InputSender.cpp)
target_include_directories(cs2wall_aimcore PUBLIC src)
target_link_libraries(cs2wall_aimcore PUBLIC cs2wall_math)
target_compile_definitions(cs2wall_aimcore PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(cs2wall_aimcore PRIVATE /W4 /permissive- /utf-8 /EHsc)

add_executable(test_aimcore tests/test_aimcore.cpp)
target_link_libraries(test_aimcore PRIVATE cs2wall_aimcore)
target_compile_options(test_aimcore PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME aimcore COMMAND test_aimcore)

# Headless UI test: Dear ImGui built a second time with aborting assertions (tests/imgui_test_config.h),
# no backend, no window. Renders the menu and the aim overlay against fabricated statuses.
add_library(imgui_checked STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
target_include_directories(imgui_checked PUBLIC ${imgui_SOURCE_DIR})
target_compile_definitions(imgui_checked PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE
  "IMGUI_USER_CONFIG=\"${CMAKE_SOURCE_DIR}/tests/imgui_test_config.h\"")

add_executable(test_ui tests/test_ui.cpp
  src/ui/MenuPanel.cpp src/ui/AimPanel.cpp
  src/overlay/AimOverlay.cpp src/overlay/EspRenderer.cpp
  src/entities/EntityManager.cpp src/core/EntityBuffer.cpp src/core/FrameTiming.cpp src/core/Log.cpp
  src/config/Config.cpp src/cs2/Offsets.cpp src/cs2/Process.cpp)
target_include_directories(test_ui PRIVATE src)
target_link_libraries(test_ui PRIVATE cs2wall_aimcore imgui_checked nlohmann_json::nlohmann_json)
target_compile_definitions(test_ui PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_compile_options(test_ui PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME ui COMMAND test_ui)

# Config persistence + offsets readiness: reads the shipped offsets/ folder, never the game.
add_executable(test_aimconfig tests/test_aimconfig.cpp src/config/Config.cpp src/cs2/Offsets.cpp)
target_include_directories(test_aimconfig PRIVATE src)
target_link_libraries(test_aimconfig PRIVATE cs2wall_math nlohmann_json::nlohmann_json)
target_compile_definitions(test_aimconfig PRIVATE CS2WALL_OFFSETS_DIR="${CMAKE_SOURCE_DIR}/offsets")
target_compile_options(test_aimconfig PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME aimconfig COMMAND test_aimconfig)
