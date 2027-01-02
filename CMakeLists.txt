cmake_minimum_required(VERSION 3.16)
project(DeskHider VERSION 0.5.2 LANGUAGES CXX RC)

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

add_executable(DeskHider WIN32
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

add_executable(core_tests tests/core_tests.cpp src/Core.cpp src/Config.cpp src/UpdateChecker.cpp src/Sha256.cpp src/Updater.cpp src/Log.cpp)
target_include_directories(core_tests PRIVATE src)
target_compile_definitions(core_tests PRIVATE ${COMMON_DEFS})
target_compile_options(core_tests PRIVATE ${COMMON_OPTIONS})
target_link_libraries(core_tests PRIVATE winhttp bcrypt)

enable_testing()
add_test(NAME core_tests COMMAND core_tests)
