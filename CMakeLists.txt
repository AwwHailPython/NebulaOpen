cmake_minimum_required(VERSION 3.20)
project(NebulaWindows LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32)
    message(FATAL_ERROR "NebulaWindows only targets Windows.")
endif()

add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

set(NEBULA_CORE_SOURCES
    src/capture.cpp
    src/monitor.cpp
    src/pattern.cpp
    src/renderer.cpp
    src/settings.cpp
    src/tracker.cpp
)

add_library(nebula_core STATIC ${NEBULA_CORE_SOURCES})
target_include_directories(nebula_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(nebula_core PUBLIC d3d11 dxgi d3dcompiler gdi32 user32 shell32 ole32)

set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
add_library(imgui STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_win32.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_dx11.cpp"
)
target_include_directories(imgui PUBLIC "${IMGUI_DIR}" "${IMGUI_DIR}/backends")
target_link_libraries(imgui PUBLIC d3d11 d3dcompiler dwmapi)

set(NEBULA_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets/nebula.ico")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/assets/nebula.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/nebula.rc" @ONLY)

add_executable(NebulaWin WIN32
    src/main.cpp
    src/app.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/nebula.rc"
)
target_link_libraries(NebulaWin PRIVATE nebula_core imgui winmm)
set_target_properties(NebulaWin PROPERTIES OUTPUT_NAME "NebulaOpen")

add_executable(render_selftest tests/render_selftest.cpp)
target_link_libraries(render_selftest PRIVATE nebula_core)

add_executable(display_probe tests/display_probe.cpp)
target_link_libraries(display_probe PRIVATE nebula_core)

add_executable(sensor_probe tests/sensor_probe.cpp)
target_link_libraries(sensor_probe PRIVATE nebula_core)

add_executable(e2e_probe tests/e2e_probe.cpp)
target_link_libraries(e2e_probe PRIVATE nebula_core)

add_executable(tracking_math_test tests/tracking_math_test.cpp)
target_link_libraries(tracking_math_test PRIVATE nebula_core)

add_executable(settings_test tests/settings_test.cpp)
target_link_libraries(settings_test PRIVATE nebula_core)
# Keep its settings.ini isolated from the application's portable config.
set_target_properties(settings_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/settings_test")

# Runtime libraries used by the XREAL sensor DLL.
set(AIRAPI_DLL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/air_api")
if(EXISTS "${AIRAPI_DLL_DIR}/AirAPI_Windows.dll")
    foreach(tool_target NebulaWin render_selftest sensor_probe e2e_probe)
        add_custom_command(TARGET ${tool_target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${AIRAPI_DLL_DIR}/AirAPI_Windows.dll" "${AIRAPI_DLL_DIR}/hidapi.dll"
                "$<TARGET_FILE_DIR:${tool_target}>"
            COMMENT "Copying AirAPI_Windows.dll and hidapi.dll")
    endforeach()
endif()

# Produce self-contained executables with MinGW so the release is not tied to
# the compiler toolchain's runtime DLLs.
if(MINGW)
    foreach(tool_target NebulaWin render_selftest display_probe sensor_probe e2e_probe tracking_math_test settings_test)
        target_link_options(${tool_target} PRIVATE -static-libgcc -static-libstdc++ -static)
    endforeach()
endif()

enable_testing()
add_test(NAME render_selftest COMMAND render_selftest --out "${CMAKE_CURRENT_BINARY_DIR}/selftest")
add_test(NAME tracking_math_test COMMAND tracking_math_test)
add_test(NAME settings_test COMMAND settings_test)
