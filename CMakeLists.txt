cmake_minimum_required(VERSION 3.16)
project(DeskHider VERSION 0.5.3 LANGUAGES CXX RC)

if(NOT WIN32)
  message(FATAL_ERROR "DeskHider 仅支持 Windows")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.ico")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/DeskHider.manifest" "${CMAKE_CURRENT_BINARY_DIR}/generated/DeskHider.manifest" @ONLY)
set(APP_MANIFEST "${CMAKE_CURRENT_BINARY_DIR}/generated/DeskHider.manifest")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resource.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/DeskHider.rc" @ONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/Version.h.in" "${CMAKE_CURRENT_BINARY_DIR}/generated/Version.h" @ONLY)

set(COMMON_OPTIONS /W4 /utf-8 /permissive-)
set(COMMON_DEFS UNICODE _UNICODE WINVER=0x0A00 _WIN32_WINNT=0x0A00)

set(DESKHIDER_SOURCES
  src/main.cpp
  src/App.cpp
  src/Core.cpp
  src/Config.cpp
  src/Hooks.cpp
  src/Log.cpp
  src/Shell.cpp
  src/Sha256.cpp
  src/UpdateChecker.cpp
  src/Updater.cpp
  src/Watchdog.cpp
  src/SettingsDialog.cpp
)

add_executable(DeskHider WIN32
  ${DESKHIDER_SOURCES}
  "${CMAKE_CURRENT_BINARY_DIR}/DeskHider.rc"
)
target_include_directories(DeskHider PRIVATE src "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(DeskHider PRIVATE ${COMMON_DEFS})
target_compile_options(DeskHider PRIVATE ${COMMON_OPTIONS})
target_link_libraries(DeskHider PRIVATE user32 shell32 advapi32 gdi32 gdiplus comctl32 uxtheme shcore dwmapi wtsapi32 winhttp bcrypt dbghelp delayimp)
if(MSVC)
  # 清单由 resource.rc 嵌入（Common Controls v6 + Per-Monitor V2 DPI），禁用链接器自动生成
  # winhttp 仅在检查更新时使用；comctl32 仅在打开设置窗口时使用；dbghelp 仅在崩溃转储时使用，延迟加载以降低常驻工作集
  target_link_options(DeskHider PRIVATE /MANIFEST:NO /DELAYLOAD:winhttp.dll /DELAYLOAD:comctl32.dll /DELAYLOAD:dbghelp.dll /DELAYLOAD:gdiplus.dll)
endif()

# 仅测试构建：允许 SendInput 注入事件进入低级钩子，用于端到端验证 X2 单击/双击和吞键逻辑。
# 正式 DeskHider.exe 仍过滤 LLMHF_INJECTED / LLKHF_INJECTED。
add_executable(DeskHiderTest WIN32
  ${DESKHIDER_SOURCES}
  "${CMAKE_CURRENT_BINARY_DIR}/DeskHider.rc"
)
target_include_directories(DeskHiderTest PRIVATE src "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(DeskHiderTest PRIVATE ${COMMON_DEFS} DESKHIDER_TEST_ACCEPT_INJECTED)
target_compile_options(DeskHiderTest PRIVATE ${COMMON_OPTIONS})
target_link_libraries(DeskHiderTest PRIVATE user32 shell32 advapi32 gdi32 gdiplus comctl32 uxtheme shcore dwmapi wtsapi32 winhttp bcrypt dbghelp delayimp)
if(MSVC)
  target_link_options(DeskHiderTest PRIVATE /MANIFEST:NO /DELAYLOAD:winhttp.dll /DELAYLOAD:comctl32.dll /DELAYLOAD:dbghelp.dll /DELAYLOAD:gdiplus.dll)
endif()

add_executable(window_fixture WIN32 tests/fixtures/window_fixture.cpp)
target_compile_definitions(window_fixture PRIVATE ${COMMON_DEFS})
target_compile_options(window_fixture PRIVATE ${COMMON_OPTIONS})
target_link_libraries(window_fixture PRIVATE user32 shell32)

add_executable(e2e_runner tests/e2e/e2e_runner.cpp tests/e2e/e2e_common.cpp)
target_include_directories(e2e_runner PRIVATE tests/e2e)
target_compile_definitions(e2e_runner PRIVATE ${COMMON_DEFS})
target_compile_options(e2e_runner PRIVATE ${COMMON_OPTIONS})
target_link_libraries(e2e_runner PRIVATE user32 shell32 gdi32)

add_executable(core_tests tests/core_tests.cpp src/Core.cpp src/Config.cpp src/UpdateChecker.cpp src/Sha256.cpp src/Updater.cpp src/Log.cpp)
target_include_directories(core_tests PRIVATE src)
target_compile_definitions(core_tests PRIVATE ${COMMON_DEFS})
target_compile_options(core_tests PRIVATE ${COMMON_OPTIONS})
target_link_libraries(core_tests PRIVATE winhttp bcrypt)

enable_testing()
add_test(NAME core_tests COMMAND core_tests)
