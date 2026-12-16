cmake_minimum_required(VERSION 3.16)
project(wifiscope VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  # Single self-contained .exe: link the CRT statically.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(CTest)
option(WIFISCOPE_BUILD_TESTS "Build the WiFiScope test executable" ON)

set(WIFISCOPE_CORE_SOURCES
  src/core/util.cpp
  src/core/oui_table.cpp
  src/core/ie_parser.cpp
  src/core/frames.cpp
  src/core/monitor_engine.cpp
  src/core/json_export.cpp
)

add_library(wifiscope_core STATIC ${WIFISCOPE_CORE_SOURCES})
target_include_directories(wifiscope_core PUBLIC src)
if(WIN32)
  target_compile_definitions(wifiscope_core PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

add_executable(wifiscope
  src/main.cpp
  src/app.cpp
  src/ui.cpp
  src/platform/platform_common.cpp
)
target_link_libraries(wifiscope PRIVATE wifiscope_core)

if(WIN32)
  target_sources(wifiscope PRIVATE
    src/platform/windows_platform.cpp
    src/monitor/monitor_windows.cpp
  )
  target_compile_definitions(wifiscope PRIVATE
    UNICODE _UNICODE _WIN32_WINNT=0x0A00 NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS
  )
  target_link_libraries(wifiscope PRIVATE wlanapi advapi32)
elseif(UNIX AND NOT APPLE)
  target_sources(wifiscope PRIVATE
    src/platform/linux_netlink.cpp
    src/platform/linux_platform.cpp
    src/monitor/monitor_linux.cpp
  )
  target_link_libraries(wifiscope PRIVATE wifiscope_core)
else()
  message(FATAL_ERROR "WiFiScope supports Windows and Linux only")
endif()

if(MSVC)
  target_compile_options(wifiscope_core PRIVATE /W4 /utf-8 /permissive-)
  target_compile_options(wifiscope PRIVATE /W4 /utf-8 /permissive-)
else()
  target_compile_options(wifiscope_core PRIVATE -Wall -Wextra)
  target_compile_options(wifiscope PRIVATE -Wall -Wextra)
endif()

if(WIFISCOPE_BUILD_TESTS AND BUILD_TESTING)
  add_executable(wifiscope_tests tests/test_core.cpp)
  target_link_libraries(wifiscope_tests PRIVATE wifiscope_core)
  if(MSVC)
    target_compile_options(wifiscope_tests PRIVATE /W4 /utf-8 /permissive-)
    target_compile_definitions(wifiscope_tests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
  else()
    target_compile_options(wifiscope_tests PRIVATE -Wall -Wextra)
  endif()
  add_test(NAME wifiscope_tests COMMAND wifiscope_tests)
endif()
