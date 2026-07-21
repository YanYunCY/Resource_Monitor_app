add_library(resource_monitor_core STATIC
    core/SamplingCoordinator.cpp
    core/SamplingSessionState.cpp
    core/SnapshotMailbox.cpp
    core/SyntheticCollector.cpp
    domain/MetricSample.cpp
    domain/Snapshot.cpp
    presentation/MetricFormatter.cpp
    presentation/MonitorDisplayState.cpp
)

add_library(ResourceMonitor::Core ALIAS resource_monitor_core)

target_include_directories(resource_monitor_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(resource_monitor_core PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(resource_monitor_core PRIVATE /utf-8)
endif()
resource_monitor_enable_warnings(resource_monitor_core)

if(WIN32 AND RESOURCE_MONITOR_BUILD_WIN32_APP)
    add_executable(ResourceMonitor WIN32
        win32/AppController.cpp
        win32/WinMain.cpp
    )

    target_include_directories(ResourceMonitor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(ResourceMonitor PRIVATE cxx_std_20)
    target_compile_definitions(ResourceMonitor PRIVATE
        UNICODE
        _UNICODE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
    )
    if(MSVC)
        target_compile_options(ResourceMonitor PRIVATE /utf-8)
    endif()
    target_link_libraries(ResourceMonitor PRIVATE
        ResourceMonitor::Core
        ResourceMonitor::Win32Support
        d2d1
        dwrite
        gdi32
        ole32
        shell32
        user32
    )
    resource_monitor_enable_warnings(ResourceMonitor)
endif()

if(WIN32)
    add_library(resource_monitor_win32_support STATIC
        win32/D2DRenderer.cpp
        win32/PopupWindow.cpp
        win32/SmokeProtocol.cpp
        win32/TrayIcon.cpp
        win32/WindowsCpuCollector.cpp
        win32/WindowsDiskMetricProvider.cpp
        win32/WindowsGpuMetricProvider.cpp
        win32/WindowsNetworkMetricProvider.cpp
        win32/WindowsResourceCollector.cpp
    )

    add_library(ResourceMonitor::Win32Support ALIAS resource_monitor_win32_support)

    target_include_directories(resource_monitor_win32_support
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}
    )

    target_compile_features(resource_monitor_win32_support PUBLIC cxx_std_20)
    target_compile_definitions(resource_monitor_win32_support
        PUBLIC
            UNICODE
            _UNICODE
            NOMINMAX
            WIN32_LEAN_AND_MEAN
    )
    if(MSVC)
        target_compile_options(resource_monitor_win32_support PRIVATE /utf-8)
    endif()
    target_link_libraries(resource_monitor_win32_support
        PUBLIC
            ResourceMonitor::Core
            d2d1
            dwrite
            dxcore
            dxgi
            gdi32
            iphlpapi
            pdh
            shell32
            user32
    )
    resource_monitor_enable_warnings(resource_monitor_win32_support)
endif()
