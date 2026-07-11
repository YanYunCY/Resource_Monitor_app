cmake_minimum_required(VERSION 3.27)

project(ResourceMonitor
    VERSION 0.1.0
    DESCRIPTION "A low-overhead desktop resource monitor"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
include(cmake/CompilerWarnings.cmake)

option(
    RESOURCE_MONITOR_BUILD_WIN32_APP
    "Build the native Win32 tray application"
    ON
)

add_subdirectory(src)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
