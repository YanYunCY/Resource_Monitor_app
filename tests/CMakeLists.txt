add_executable(resource_monitor_build_contract_test
    build_contract_test.cpp
)
resource_monitor_enable_warnings(resource_monitor_build_contract_test)
add_test(
    NAME resource_monitor.build_contract.cxx20
    COMMAND resource_monitor_build_contract_test
)

function(resource_monitor_add_core_test target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE resource_monitor_core)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8)
    endif()
    resource_monitor_enable_warnings(${target})
    add_test(NAME resource_monitor.${target} COMMAND ${target})
endfunction()

resource_monitor_add_core_test(metric_sample_test metric_sample_test.cpp)
resource_monitor_add_core_test(synthetic_collector_test synthetic_collector_test.cpp)
resource_monitor_add_core_test(sampling_coordinator_test sampling_coordinator_test.cpp)
resource_monitor_add_core_test(sampling_coordinator_exception_test sampling_coordinator_exception_test.cpp)
set_tests_properties(resource_monitor.sampling_coordinator_exception_test PROPERTIES TIMEOUT 30)
resource_monitor_add_core_test(sampling_coordinator_lifecycle_test sampling_coordinator_lifecycle_test.cpp)
set_tests_properties(resource_monitor.sampling_coordinator_lifecycle_test PROPERTIES TIMEOUT 30)
resource_monitor_add_core_test(snapshot_mailbox_test snapshot_mailbox_test.cpp)
resource_monitor_add_core_test(sampling_session_state_test sampling_session_state_test.cpp)
resource_monitor_add_core_test(metric_formatter_test metric_formatter_test.cpp)
resource_monitor_add_core_test(monitor_display_state_test monitor_display_state_test.cpp)
resource_monitor_add_core_test(visibility_policy_test visibility_policy_test.cpp)

if(WIN32)
    add_executable(popup_window_test popup_window_test.cpp)
    target_link_libraries(popup_window_test PRIVATE
        ResourceMonitor::Win32Support
        ole32
        windowscodecs
    )
    target_include_directories(popup_window_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
    )
    if(MSVC)
        target_compile_options(popup_window_test PRIVATE /utf-8)
    endif()
    resource_monitor_enable_warnings(popup_window_test)
    add_test(NAME resource_monitor.popup_window_test COMMAND popup_window_test)
    set_tests_properties(resource_monitor.popup_window_test PROPERTIES TIMEOUT 30)

    add_executable(tray_icon_test tray_icon_test.cpp)
    target_link_libraries(tray_icon_test PRIVATE ResourceMonitor::Win32Support)
    target_include_directories(tray_icon_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
    )
    if(MSVC)
        target_compile_options(tray_icon_test PRIVATE /utf-8)
    endif()
    resource_monitor_enable_warnings(tray_icon_test)
    add_test(NAME resource_monitor.tray_icon_test COMMAND tray_icon_test)

    add_executable(windows_cpu_collector_test windows_cpu_collector_test.cpp)
    target_link_libraries(windows_cpu_collector_test PRIVATE ResourceMonitor::Win32Support)
    target_include_directories(windows_cpu_collector_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
    )
    if(MSVC)
        target_compile_options(windows_cpu_collector_test PRIVATE /utf-8)
    endif()
    resource_monitor_enable_warnings(windows_cpu_collector_test)
    add_test(
        NAME resource_monitor.windows_cpu_collector_test
        COMMAND windows_cpu_collector_test
    )

    add_executable(windows_resource_collector_test windows_resource_collector_test.cpp)
    target_link_libraries(windows_resource_collector_test PRIVATE ResourceMonitor::Win32Support)
    target_include_directories(windows_resource_collector_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
    )
    if(MSVC)
        target_compile_options(windows_resource_collector_test PRIVATE /utf-8)
    endif()
    resource_monitor_enable_warnings(windows_resource_collector_test)
    add_test(
        NAME resource_monitor.windows_resource_collector_test
        COMMAND windows_resource_collector_test
    )

    add_executable(windows_disk_metric_provider_test
        windows_disk_metric_provider_test.cpp
    )
    target_link_libraries(windows_disk_metric_provider_test PRIVATE
        ResourceMonitor::Win32Support
    )
    target_include_directories(windows_disk_metric_provider_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
    )
    if(MSVC)
        target_compile_options(windows_disk_metric_provider_test PRIVATE /utf-8)
    endif()
    resource_monitor_enable_warnings(windows_disk_metric_provider_test)
    add_test(
        NAME resource_monitor.windows_disk_metric_provider_test
        COMMAND windows_disk_metric_provider_test
    )

    add_executable(windows_network_metric_provider_test
        windows_network_metric_provider_test.cpp
    )
    target_link_libraries(windows_network_metric_provider_test PRIVATE
        ResourceMonitor::Win32Support
    )
    target_include_directories(windows_network_metric_provider_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
    )
    if(MSVC)
        target_compile_options(windows_network_metric_provider_test PRIVATE /utf-8)
    endif()
    resource_monitor_enable_warnings(windows_network_metric_provider_test)
    add_test(
        NAME resource_monitor.windows_network_metric_provider_test
        COMMAND windows_network_metric_provider_test
    )

    add_executable(windows_gpu_metric_provider_test
        windows_gpu_metric_provider_test.cpp
    )
    target_link_libraries(windows_gpu_metric_provider_test PRIVATE
        ResourceMonitor::Win32Support
    )
    target_include_directories(windows_gpu_metric_provider_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
    )
    if(MSVC)
        target_compile_options(windows_gpu_metric_provider_test PRIVATE /utf-8)
    endif()
    resource_monitor_enable_warnings(windows_gpu_metric_provider_test)
    add_test(
        NAME resource_monitor.windows_gpu_metric_provider_test
        COMMAND windows_gpu_metric_provider_test
    )

    if(RESOURCE_MONITOR_BUILD_WIN32_APP)
        add_executable(resource_monitor_win32_smoke_test win32_smoke_test.cpp)
        target_link_libraries(resource_monitor_win32_smoke_test PRIVATE
            ResourceMonitor::Win32Support
        )
        target_include_directories(resource_monitor_win32_smoke_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
        )
        target_compile_definitions(resource_monitor_win32_smoke_test PRIVATE
            RESOURCE_MONITOR_EXE_PATH=L"$<TARGET_FILE:ResourceMonitor>"
        )
        if(MSVC)
            target_compile_options(resource_monitor_win32_smoke_test PRIVATE /utf-8)
        endif()
        resource_monitor_enable_warnings(resource_monitor_win32_smoke_test)
        add_dependencies(resource_monitor_win32_smoke_test ResourceMonitor)
        add_test(
            NAME resource_monitor.win32_smoke
            COMMAND resource_monitor_win32_smoke_test
        )
        set_tests_properties(resource_monitor.win32_smoke PROPERTIES TIMEOUT 30)
    endif()
endif()
