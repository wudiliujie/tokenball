cmake_minimum_required(VERSION 3.20)
project(TokenBall CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --- Third-party: nlohmann/json (single header, manually downloaded) ----------
set(TB_JSON_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann/json.hpp")
if(NOT EXISTS "${TB_JSON_HEADER}")
    message(FATAL_ERROR
        "Missing third_party/nlohmann/json.hpp. "
        "Download it from "
        "https://github.com/nlohmann/json/releases/latest/download/json.hpp "
        "and place it at: ${TB_JSON_HEADER}. "
        "See client/third_party/README.md.")
endif()

add_library(tb_json INTERFACE)
target_include_directories(tb_json INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

# --- MSVC platform switches --------------------------------------------------
if(MSVC)
    add_compile_options(/utf-8 /W4 /permissive-)
    # Static CRT so the exe ships without VC redist dependency.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()

# --- DTO library (cross-platform, header-only deps) --------------------------
add_library(tb_dto STATIC
    src/Dto.cpp
)
target_include_directories(tb_dto PUBLIC src)
target_link_libraries(tb_dto PUBLIC tb_json)

# --- Windows-only HTTP layer + CLI -------------------------------------------
if(WIN32)
    add_library(tb_http STATIC
        src/HttpClient.cpp
    )
    target_include_directories(tb_http PUBLIC src)
    target_link_libraries(tb_http PUBLIC winhttp)

    add_executable(tokenball_cli src/cli_main.cpp)
    target_link_libraries(tokenball_cli PRIVATE tb_dto tb_http)
    set_target_properties(tokenball_cli PROPERTIES WIN32_EXECUTABLE OFF)

    # --- TokenBall.exe (GUI subsystem) -- stage E + G + I ----------------
    # GDI+ / UpdateLayeredWindow pipeline. Compiles unconditionally on Windows.
    # Stage G adds Worker (background HTTP) + Autostart (HKCU registry).
    # Stage I adds MonitorState (multi-monitor memory) + FullscreenWatcher
    # (SetWinEventHook). Both are user32-only so no extra link deps.
    add_executable(TokenBall WIN32
        src/gui_main.cpp
        src/BallWindow.cpp
        src/Worker.cpp
        src/Autostart.cpp
        src/MonitorState.cpp
        src/FullscreenWatcher.cpp
        src/AppConfig.cpp
        src/StatsCache.cpp
    )
    target_link_libraries(TokenBall PRIVATE
        tb_dto tb_http tb_json
        gdiplus user32 gdi32 shell32 advapi32 winhttp
    )

    # Optional Direct2D / DirectComposition pipeline. OFF by default; turn ON to
    # build the second BallWindowDComp.cpp implementation alongside the GDI+ one.
    option(TOKENBALL_USE_DCOMP "Enable Direct2D/DirectComposition pipeline" OFF)
    if(TOKENBALL_USE_DCOMP)
        target_sources(TokenBall PRIVATE src/BallWindowDComp.cpp)
        target_compile_definitions(TokenBall PRIVATE TOKENBALL_USE_DCOMP=1)
        target_link_libraries(TokenBall PRIVATE
            d3d11 dxgi d2d1 dwrite dcomp
        )
    endif()
endif()

# --- Linux-only tests (parsing layer + pure rendering helpers) ---------------
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(dto_test test/dto_test.cpp)
    target_link_libraries(dto_test PRIVATE tb_dto)

    # BallLogic.h is header-only and Win32-free, so the level/thousands logic
    # can be unit-tested on the Linux dev box before any cross-build attempt.
    add_executable(level_test test/level_test.cpp)
    target_include_directories(level_test PRIVATE src)

    # Stage G: backoff schedule is pure constexpr/header so it can be exercised
    # on Linux without WinHTTP. URL validation in BallWindow lives behind Win32
    # so that part is "to verify on Windows".
    add_executable(retry_test test/retry_test.cpp)
    target_include_directories(retry_test PRIVATE src)

    # Stage I: monitor migration policy is in monitor_state_logic.h (Win32-free
    # template). Real HMONITOR / EnumDisplayMonitors plumbing in
    # MonitorState.cpp is "to verify on Windows".
    add_executable(monitor_state_test test/monitor_state_test.cpp)
    target_include_directories(monitor_state_test PRIVATE src)

    # Stage H: AppConfig serialize/deserialize is in app_config_logic.h
    # (Win32-free, nlohmann::json only). Real %APPDATA%/SHGetFolderPath/
    # MoveFileExW plumbing in AppConfig.cpp is "to verify on Windows".
    add_executable(app_config_test test/app_config_test.cpp)
    target_include_directories(app_config_test PRIVATE src)
    target_link_libraries(app_config_test PRIVATE tb_json)

    enable_testing()
    add_test(NAME dto_test            COMMAND dto_test)
    add_test(NAME level_test          COMMAND level_test)
    add_test(NAME retry_test          COMMAND retry_test)
    add_test(NAME monitor_state_test  COMMAND monitor_state_test)
    add_test(NAME app_config_test     COMMAND app_config_test)
endif()
