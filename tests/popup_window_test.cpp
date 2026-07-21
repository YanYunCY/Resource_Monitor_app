#include "win32/D2DRenderer.h"
#include "win32/PopupWindow.h"
#include "TestSupport.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;
using namespace resource_monitor;
using namespace resource_monitor::win32;

constexpr float kPreferredWidthDip = 360.0F;
constexpr float kPreferredHeightDip = 366.0F;
constexpr int kMarginDip = 12;
constexpr std::array<UINT, 4> kCaptureDpis{96u, 120u, 144u, 192u};

[[nodiscard]] int scaleDip(int dip, UINT dpi) noexcept
{
    return MulDiv(dip, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

[[nodiscard]] float width(const D2D1_RECT_F& rectangle) noexcept
{
    return rectangle.right - rectangle.left;
}

[[nodiscard]] float height(const D2D1_RECT_F& rectangle) noexcept
{
    return rectangle.bottom - rectangle.top;
}

[[nodiscard]] bool contains(
    const D2D1_RECT_F& outer,
    const D2D1_RECT_F& inner
) noexcept
{
    return inner.left >= outer.left && inner.top >= outer.top
        && inner.right <= outer.right && inner.bottom <= outer.bottom
        && width(inner) > 0.0F && height(inner) > 0.0F;
}

[[nodiscard]] bool overlaps(
    const D2D1_RECT_F& left,
    const D2D1_RECT_F& right
) noexcept
{
    return left.left < right.right && right.left < left.right
        && left.top < right.bottom && right.top < left.bottom;
}

[[nodiscard]] bool equals(
    const D2D1_RECT_F& actual,
    const D2D1_RECT_F& expected
) noexcept
{
    return actual.left == expected.left && actual.top == expected.top
        && actual.right == expected.right && actual.bottom == expected.bottom;
}

[[nodiscard]] std::size_t slotIndex(PopupMetricSlot slot) noexcept
{
    return static_cast<std::size_t>(slot);
}

void testPureLayoutGeometry()
{
    const PopupLayout layout = popupLayout();
    test::require(layout.client.left == 0.0F && layout.client.top == 0.0F
                      && width(layout.client) == kPreferredWidthDip
                      && height(layout.client) == kPreferredHeightDip,
                  "preferred popup layout must be exactly 360 x 366 DIP");
    test::require(layout.metrics.size() == 11u && layout.separators.size() == 3u,
                  "layout must expose eleven metrics and three restrained separators");
    test::require(equals(layout.title, D2D1::RectF(12.0F, 4.0F, 348.0F, 28.0F)),
                  "title rectangle must remain stable inside the preferred client");

    const std::array<PopupMetricLayout, 11> expectedMetrics{
        PopupMetricLayout{
            D2D1::RectF(12.0F, 32.0F, 120.0F, 50.0F),
            D2D1::RectF(12.0F, 50.0F, 120.0F, 90.0F),
            D2D1::RectF(12.0F, 90.0F, 120.0F, 108.0F)},
        PopupMetricLayout{
            D2D1::RectF(126.0F, 32.0F, 234.0F, 50.0F),
            D2D1::RectF(126.0F, 50.0F, 234.0F, 90.0F),
            D2D1::RectF(126.0F, 90.0F, 234.0F, 108.0F)},
        PopupMetricLayout{
            D2D1::RectF(240.0F, 32.0F, 348.0F, 50.0F),
            D2D1::RectF(240.0F, 50.0F, 348.0F, 90.0F),
            D2D1::RectF(240.0F, 90.0F, 348.0F, 108.0F)},
        PopupMetricLayout{
            D2D1::RectF(12.0F, 116.0F, 116.0F, 134.0F),
            D2D1::RectF(12.0F, 134.0F, 116.0F, 160.0F),
            D2D1::RectF(12.0F, 160.0F, 116.0F, 178.0F)},
        PopupMetricLayout{
            D2D1::RectF(122.0F, 116.0F, 238.0F, 134.0F),
            D2D1::RectF(122.0F, 134.0F, 238.0F, 160.0F),
            D2D1::RectF(122.0F, 160.0F, 238.0F, 178.0F)},
        PopupMetricLayout{
            D2D1::RectF(244.0F, 116.0F, 348.0F, 134.0F),
            D2D1::RectF(244.0F, 134.0F, 348.0F, 160.0F),
            D2D1::RectF(244.0F, 160.0F, 348.0F, 178.0F)},
        PopupMetricLayout{
            D2D1::RectF(12.0F, 186.0F, 132.0F, 230.0F),
            D2D1::RectF(132.0F, 186.0F, 348.0F, 212.0F),
            D2D1::RectF(132.0F, 212.0F, 348.0F, 230.0F)},
        PopupMetricLayout{
            D2D1::RectF(12.0F, 232.0F, 174.0F, 250.0F),
            D2D1::RectF(12.0F, 250.0F, 174.0F, 276.0F),
            D2D1::RectF(12.0F, 276.0F, 174.0F, 294.0F)},
        PopupMetricLayout{
            D2D1::RectF(186.0F, 232.0F, 348.0F, 250.0F),
            D2D1::RectF(186.0F, 250.0F, 348.0F, 276.0F),
            D2D1::RectF(186.0F, 276.0F, 348.0F, 294.0F)},
        PopupMetricLayout{
            D2D1::RectF(12.0F, 302.0F, 174.0F, 320.0F),
            D2D1::RectF(12.0F, 320.0F, 174.0F, 346.0F),
            D2D1::RectF(12.0F, 346.0F, 174.0F, 364.0F)},
        PopupMetricLayout{
            D2D1::RectF(186.0F, 302.0F, 348.0F, 320.0F),
            D2D1::RectF(186.0F, 320.0F, 348.0F, 346.0F),
            D2D1::RectF(186.0F, 346.0F, 348.0F, 364.0F)},
    };
    for (std::size_t index = 0; index < expectedMetrics.size(); ++index) {
        test::require(equals(layout.metrics[index].label, expectedMetrics[index].label)
                          && equals(layout.metrics[index].value,
                                    expectedMetrics[index].value)
                          && equals(layout.metrics[index].status,
                                    expectedMetrics[index].status),
                      "metric rectangles must match the frozen deterministic geometry");
    }
    test::require(equals(layout.separators[0],
                         D2D1::RectF(12.0F, 112.0F, 348.0F, 113.0F))
                      && equals(layout.separators[1],
                                D2D1::RectF(12.0F, 182.0F, 348.0F, 183.0F))
                      && equals(layout.separators[2],
                                D2D1::RectF(12.0F, 298.0F, 348.0F, 299.0F)),
                  "separator coordinates must match the frozen deterministic geometry");

    test::require(popupMetricLabel(PopupMetricSlot::GpuUsage) == L"独显使用率"
                      && popupMetricLabel(PopupMetricSlot::GpuDedicatedMemory)
                          == L"独显显存"
                      && popupMetricLabel(PopupMetricSlot::GpuTemperature)
                          == L"独显温度",
                  "production GPU labels must match the exact frozen UI strings");

    std::vector<D2D1_RECT_F> textRectangles;
    textRectangles.reserve(layout.metrics.size() * 3u);
    for (const auto& metric : layout.metrics) {
        test::require(contains(layout.client, metric.label)
                          && contains(layout.client, metric.value)
                          && contains(layout.client, metric.status),
                      "every label/value/status rectangle must stay inside 360 x 366 DIP");
        test::require(!overlaps(metric.label, metric.value)
                          && !overlaps(metric.label, metric.status)
                          && !overlaps(metric.value, metric.status),
                      "one metric's label/value/status rectangles must not overlap");
        textRectangles.push_back(metric.label);
        textRectangles.push_back(metric.value);
        textRectangles.push_back(metric.status);
    }
    for (std::size_t left = 0; left < textRectangles.size(); ++left) {
        for (std::size_t right = left + 1u; right < textRectangles.size(); ++right) {
            test::require(!overlaps(textRectangles[left], textRectangles[right]),
                          "no label/value/status region may overlap another metric");
        }
    }
    for (const auto& separator : layout.separators) {
        test::require(contains(layout.client, separator) && width(separator) > 300.0F
                          && height(separator) <= 1.0F,
                      "separator must be a subtle full-width horizontal rule");
    }

    const auto& cpu = layout.metrics[slotIndex(PopupMetricSlot::CpuUsage)];
    const auto& memory = layout.metrics[slotIndex(PopupMetricSlot::MemoryUsage)];
    const auto& temperature =
        layout.metrics[slotIndex(PopupMetricSlot::CpuTemperature)];
    test::require(cpu.label.top == memory.label.top
                      && memory.label.top == temperature.label.top
                      && cpu.label.left < memory.label.left
                      && memory.label.left < temperature.label.left,
                  "top row must retain three stable columns");

    const auto& capacity =
        layout.metrics[slotIndex(PopupMetricSlot::SystemDiskCapacity)];
    const auto& gpuUsage = layout.metrics[slotIndex(PopupMetricSlot::GpuUsage)];
    const auto& gpuMemory =
        layout.metrics[slotIndex(PopupMetricSlot::GpuDedicatedMemory)];
    const auto& gpuTemperature =
        layout.metrics[slotIndex(PopupMetricSlot::GpuTemperature)];
    const auto& diskRead = layout.metrics[slotIndex(PopupMetricSlot::DiskRead)];
    const auto& diskWrite = layout.metrics[slotIndex(PopupMetricSlot::DiskWrite)];
    const auto& networkReceive =
        layout.metrics[slotIndex(PopupMetricSlot::NetworkReceive)];
    const auto& networkSend = layout.metrics[slotIndex(PopupMetricSlot::NetworkSend)];
    test::require(gpuUsage.label.top == gpuMemory.label.top
                      && gpuMemory.label.top == gpuTemperature.label.top
                      && width(gpuUsage.label) == width(gpuTemperature.label)
                      && width(gpuMemory.label) > width(gpuUsage.label)
                      && gpuUsage.label.right <= gpuMemory.label.left
                      && gpuMemory.label.right <= gpuTemperature.label.left,
                  "GPU band must use equal side cells and a wider center VRAM cell");
    test::require(capacity.label.left == cpu.label.left
                      && capacity.label.right <= capacity.value.left
                      && capacity.value.right == temperature.label.right
                      && capacity.label.top == 186.0F,
                  "system capacity must use one full-width label/value line");
    test::require(diskRead.label.top == diskWrite.label.top
                      && diskRead.label.right <= diskWrite.label.left,
                  "disk read/write must occupy non-overlapping half-width cells");
    test::require(networkReceive.label.top == networkSend.label.top
                      && networkReceive.label.right <= networkSend.label.left
                      && networkReceive.label.top > diskRead.label.top,
                  "network receive/send must occupy the lower half-width row");
    test::require(layout.separators[0].top < gpuUsage.label.top
                      && layout.separators[1].top < capacity.label.top
                      && layout.separators[2].top < networkReceive.label.top,
                  "separators must preserve the four unframed visual groups");
}

void requirePlacementContained(const PopupPlacement& placement, const RECT& workArea)
{
    test::require(placement.x >= workArea.left && placement.y >= workArea.top,
                  "popup origin must remain inside work area including negative coordinates");
    test::require(placement.x + static_cast<LONG>(placement.pixelWidth) <= workArea.right
                      && placement.y + static_cast<LONG>(placement.pixelHeight)
                          <= workArea.bottom,
                  "popup extent must remain inside work area");
}

void testDpiPlacementAndFallback()
{
    for (const UINT dpi : kCaptureDpis) {
        const LONG originX = -scaleDip(1920, dpi);
        const LONG originY = -scaleDip(1080, dpi);
        const RECT workArea{
            originX,
            originY,
            0,
            0,
        };
        const auto placement = popupPlacement(workArea, dpi);
        test::require(placement.pixelWidth == static_cast<UINT>(scaleDip(360, dpi))
                          && placement.pixelHeight
                              == static_cast<UINT>(scaleDip(366, dpi)),
                      "supported DPI must preserve the preferred DIP client size");
        test::require(!placement.clipsPreferredContent,
                      "large work area must not enter fallback clipping");
        requirePlacementContained(placement, workArea);
        test::require(workArea.right
                              - (placement.x + static_cast<LONG>(placement.pixelWidth))
                          == scaleDip(kMarginDip, dpi)
                          && workArea.bottom
                              - (placement.y + static_cast<LONG>(placement.pixelHeight))
                          == scaleDip(kMarginDip, dpi),
                      "supported work area must preserve the exact 12-DIP margin");
    }

    for (const UINT dpi : kCaptureDpis) {
        const RECT boundaryWorkArea{
            -scaleDip(384, dpi),
            -scaleDip(390, dpi),
            0,
            0,
        };
        const auto boundary = popupPlacement(boundaryWorkArea, dpi);
        test::require(boundary.pixelWidth == static_cast<UINT>(scaleDip(360, dpi))
                          && boundary.pixelHeight
                              == static_cast<UINT>(scaleDip(366, dpi))
                          && !boundary.clipsPreferredContent,
                      "384 x 390 effective DIP must preserve preferred GPU layout");
        requirePlacementContained(boundary, boundaryWorkArea);
        test::require(boundary.x == boundaryWorkArea.left + scaleDip(12, dpi)
                          && boundary.y == boundaryWorkArea.top + scaleDip(12, dpi),
                      "boundary work area must preserve the exact 12-DIP margin");
    }

    for (const UINT dpi : kCaptureDpis) {
        const RECT workArea{
            -scaleDip(640, dpi),
            -scaleDip(480, dpi),
            -scaleDip(320, dpi),
            -scaleDip(240, dpi),
        };
        const auto fallback = popupPlacement(workArea, dpi);
        test::require(fallback.pixelWidth == static_cast<UINT>(scaleDip(320, dpi))
                          && fallback.pixelHeight
                              == static_cast<UINT>(scaleDip(240, dpi)),
                      "below-boundary fallback client must equal the 320 x 240 work area");
        test::require(fallback.clipsPreferredContent,
                      "below-boundary fallback must explicitly clip preferred content");
        requirePlacementContained(fallback, workArea);
        test::require(fallback.x == workArea.left && fallback.y == workArea.top,
                      "full-work-area fallback must clamp to its negative origin");
    }

    const PopupLayout layout = popupLayout();
    test::require(width(layout.client) == kPreferredWidthDip
                      && height(layout.client) == kPreferredHeightDip,
                  "fallback placement must not resize or reflow preferred geometry");
}

void requireNativeBounds(HWND window, const PopupPlacement& expected)
{
    RECT windowRect{};
    RECT clientRect{};
    test::require(GetWindowRect(window, &windowRect) != FALSE
                      && GetClientRect(window, &clientRect) != FALSE,
                  "native popup bounds and client must be observable");
    test::require(windowRect.left == expected.x && windowRect.top == expected.y
                      && windowRect.right - windowRect.left
                          == static_cast<LONG>(expected.pixelWidth)
                      && windowRect.bottom - windowRect.top
                          == static_cast<LONG>(expected.pixelHeight),
                  "native popup bounds must apply the production placement exactly");
    test::require(clientRect.left == 0 && clientRect.top == 0
                      && clientRect.right == static_cast<LONG>(expected.pixelWidth)
                      && clientRect.bottom == static_cast<LONG>(expected.pixelHeight),
                  "borderless native popup client must match the placed pixel size");
}

void testNativeWindowLifecycleAndPreferredSize()
{
    D2DRenderer renderer;
    test::require(SUCCEEDED(renderer.initialize()),
                  "native popup test must initialize the production renderer");
    std::vector<PanelVisibility> visibilityChanges;
    PopupWindow popup(renderer, [&](PanelVisibility visibility) {
        visibilityChanges.push_back(visibility);
    });

    const HINSTANCE instance = GetModuleHandleW(nullptr);
    const HWND owner = GetDesktopWindow();
    test::require(instance != nullptr && owner != nullptr,
                  "Win32 popup test fixtures must be available");
    test::require(popup.create(instance, owner), "popup must create successfully");

    const FormattedMetric unavailable{L"—", L"暂时不可用"};
    MonitorDisplayState state;
    state.cpuUsage = unavailable;
    state.memoryUsage = unavailable;
    state.cpuTemperature = unavailable;
    state.gpuUsage = FormattedMetric{L"—", L"未检测到独立显卡"};
    state.gpuDedicatedMemory = FormattedMetric{L"—", L"未检测到独立显卡"};
    state.gpuTemperature = FormattedMetric{L"—", L"不支持"};
    state.systemDiskCapacity = unavailable;
    state.diskReadRate = unavailable;
    state.diskWriteRate = unavailable;
    state.networkReceiveRate = unavailable;
    state.networkSendRate = unavailable;
    popup.setDisplayState(state);

    const HWND popupHandle = popup.handle();
    test::require(popupHandle != nullptr && IsWindow(popupHandle) != FALSE,
                  "created popup must expose a valid HWND before native placement tests");

    for (const UINT testDpi : kCaptureDpis) {
        const RECT negativeWorkArea{
            -scaleDip(1920, testDpi),
            -scaleDip(1080, testDpi),
            0,
            0,
        };
        const PopupPlacement preferred = popupPlacement(negativeWorkArea, testDpi);
        popup.placeInWorkArea(negativeWorkArea, testDpi);
        requireNativeBounds(popupHandle, preferred);

        const RECT fallbackWorkArea{
            -scaleDip(640, testDpi),
            -scaleDip(480, testDpi),
            -scaleDip(320, testDpi),
            -scaleDip(240, testDpi),
        };
        const PopupPlacement fallback = popupPlacement(fallbackWorkArea, testDpi);
        popup.placeInWorkArea(fallbackWorkArea, testDpi);
        requireNativeBounds(popupHandle, fallback);
    }

    popup.showNearWorkArea();
    test::require(popupHandle != nullptr && IsWindow(popupHandle) != FALSE,
                  "showing popup must preserve a valid HWND");
    test::require(popup.visible(), "popup must report visible after showing");
    static_cast<void>(UpdateWindow(popupHandle));
    test::require(popup.paintCount() > 0u,
                  "visible native popup must complete a production HWND paint");

    UINT dpi = GetDpiForWindow(popupHandle);
    if (dpi == 0u) {
        dpi = USER_DEFAULT_SCREEN_DPI;
    }
    RECT clientRect{};
    test::require(GetClientRect(popupHandle, &clientRect) != FALSE,
                  "native popup client rectangle must be observable");
    test::require(clientRect.right - clientRect.left == scaleDip(360, dpi)
                      && clientRect.bottom - clientRect.top == scaleDip(366, dpi),
                  "native popup must apply the preferred client size at its actual DPI");

    const HMONITOR monitor = MonitorFromWindow(popupHandle, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    test::require(monitor != nullptr
                      && GetMonitorInfoW(monitor, &monitorInfo) != FALSE,
                  "native DPI integration test must resolve the popup monitor");
    for (const UINT testDpi : kCaptureDpis) {
        RECT suggested = monitorInfo.rcWork;
        static_cast<void>(SendMessageW(
            popupHandle,
            WM_DPICHANGED,
            MAKEWPARAM(testDpi, testDpi),
            reinterpret_cast<LPARAM>(&suggested)
        ));
        requireNativeBounds(
            popupHandle,
            popupPlacement(monitorInfo.rcWork, testDpi)
        );
    }

    popup.showNearWorkArea();
    static_cast<void>(UpdateWindow(popupHandle));
    const UINT actualDpi = GetDpiForWindow(popupHandle);
    test::require(actualDpi != 0u,
                  "visible popup must expose its real monitor DPI before fallback paint");
    const RECT nativeFallbackWorkArea{
        monitorInfo.rcWork.left,
        monitorInfo.rcWork.top,
        monitorInfo.rcWork.left + scaleDip(320, actualDpi),
        monitorInfo.rcWork.top + scaleDip(240, actualDpi),
    };
    const PopupPlacement nativeFallback = popupPlacement(
        nativeFallbackWorkArea,
        actualDpi
    );
    const std::uint64_t beforeFallbackPaint = popup.paintCount();
    popup.placeInWorkArea(nativeFallbackWorkArea, actualDpi);
    static_cast<void>(UpdateWindow(popupHandle));
    requireNativeBounds(popupHandle, nativeFallback);
    test::require(popup.paintCount() > beforeFallbackPaint,
                  "visible 320 x 240 native fallback must paint through target clipping");
    const PopupLayout fallbackLayout = popupLayout();
    test::require(width(fallbackLayout.client) == kPreferredWidthDip
                      && height(fallbackLayout.client) == kPreferredHeightDip,
                  "native fallback paint must not reflow the preferred layout");

    popup.showNearWorkArea();
    static_cast<void>(UpdateWindow(popupHandle));

    static_cast<void>(SendMessageW(popupHandle, WM_CLOSE, 0, 0));
    test::require(IsWindow(popupHandle) != FALSE,
                  "WM_CLOSE must hide the reusable popup instead of destroying it");
    test::require(popup.handle() == popupHandle && !popup.visible(),
                  "WM_CLOSE must preserve the hidden popup for later tray toggles");
    test::require(!visibilityChanges.empty()
                      && visibilityChanges.back() == PanelVisibility::Hidden,
                  "WM_CLOSE must report the hidden visibility transition");

    const std::uint64_t hiddenPaintCount = popup.paintCount();
    state.sequence = 2u;
    popup.setDisplayState(state);
    static_cast<void>(UpdateWindow(popupHandle));
    test::require(popup.paintCount() == hiddenPaintCount,
                  "hidden state updates must not repaint the native popup");

    popup.showNearWorkArea();
    static_cast<void>(UpdateWindow(popupHandle));
    test::require(popup.paintCount() > hiddenPaintCount,
                  "showing again must paint the latest display state");

    popup.destroy();
    test::require(IsWindow(popupHandle) == FALSE && popup.handle() == nullptr,
                  "explicit destroy must release and clear the popup HWND");
}

[[nodiscard]] MonitorDisplayState captureState()
{
    const FormattedMetric unavailable{L"—", L"暂时不可用"};
    MonitorDisplayState state;
    state.sequence = 1u;
    state.cpuUsage = unavailable;
    state.memoryUsage = unavailable;
    state.cpuTemperature = unavailable;
    state.gpuUsage = FormattedMetric{L"—", L"未检测到独立显卡"};
    state.gpuDedicatedMemory = FormattedMetric{L"—", L"未检测到独立显卡"};
    state.gpuTemperature = FormattedMetric{L"—", L"不支持"};
    state.systemDiskCapacity = unavailable;
    state.diskReadRate = unavailable;
    state.diskWriteRate = unavailable;
    state.networkReceiveRate = unavailable;
    state.networkSendRate = unavailable;
    return state;
}

[[nodiscard]] MonitorDisplayState longestValueState()
{
    MonitorDisplayState state;
    state.sequence = 2u;
    state.cpuUsage = FormattedMetric{L"100%", {}};
    state.memoryUsage = FormattedMetric{L"100%", {}};
    state.cpuTemperature = FormattedMetric{L"999 °C", {}};
    state.gpuUsage = FormattedMetric{L"100%", {}};
    state.gpuDedicatedMemory = FormattedMetric{L"1023.9 / 1023.9 GiB", {}};
    state.gpuTemperature = FormattedMetric{L"—", L"不支持"};
    state.systemDiskCapacity = FormattedMetric{L"1023.9 / 1023.9 GiB", {}};
    state.diskReadRate = FormattedMetric{L"9999.9 GiB/s", {}};
    state.diskWriteRate = FormattedMetric{L"9999.9 GiB/s", {}};
    state.networkReceiveRate = FormattedMetric{L"9999.9 GiB/s", {}};
    state.networkSendRate = FormattedMetric{L"9999.9 GiB/s", {}};
    return state;
}

[[nodiscard]] MonitorDisplayState worstCaseVisualState()
{
    MonitorDisplayState state = longestValueState();
    state.sequence = 3u;
    state.cpuUsage.statusText = L"暂时不可用";
    state.memoryUsage.statusText = L"暂时不可用";
    state.cpuTemperature.statusText = L"暂时不可用";
    state.gpuUsage.statusText = L"暂时不可用";
    state.gpuDedicatedMemory.statusText = L"暂时不可用";
    state.systemDiskCapacity.statusText = L"暂时不可用";
    state.diskReadRate.statusText = L"暂时不可用";
    state.diskWriteRate.statusText = L"暂时不可用";
    state.networkReceiveRate.statusText = L"暂时不可用";
    state.networkSendRate.statusText = L"暂时不可用";
    return state;
}

[[nodiscard]] std::array<std::wstring_view, 11> longestValues()
{
    return {
        L"100%",
        L"100%",
        L"999 °C",
        L"100%",
        L"1023.9 / 1023.9 GiB",
        L"—",
        L"1023.9 / 1023.9 GiB",
        L"9999.9 GiB/s",
        L"9999.9 GiB/s",
        L"9999.9 GiB/s",
        L"9999.9 GiB/s",
    };
}

void requireTextFits(D2DRenderer& renderer, const PopupLayout& layout)
{
    const auto values = longestValues();
    const std::array<std::wstring_view, 8> statuses{
        L"正在准备",
        L"不支持",
        L"未检测到",
        L"权限不足",
        L"暂时不可用",
        L"超时",
        L"数据已过期",
        L"采样已停止",
    };

    DWRITE_TEXT_METRICS titleMetrics{};
    test::require(SUCCEEDED(renderer.measureText(
                      L"资源监视器", PopupTextRole::Title, titleMetrics))
                      && titleMetrics.widthIncludingTrailingWhitespace
                          <= width(layout.title)
                      && titleMetrics.height <= height(layout.title),
                  "production DirectWrite title must fit the frozen title rectangle");

    for (std::size_t index = 0; index < layout.metrics.size(); ++index) {
        const auto& metric = layout.metrics[index];
        DWRITE_TEXT_METRICS metrics{};
        test::require(SUCCEEDED(renderer.measureText(
                          popupMetricLabel(static_cast<PopupMetricSlot>(index)),
                          PopupTextRole::Label,
                          metrics)),
                      "production DirectWrite label measurement must succeed");
        test::require(metrics.widthIncludingTrailingWhitespace <= width(metric.label)
                          && metrics.height <= height(metric.label),
                      "every production label must fit its supported rectangle");

        const auto valueRole = index < 3u
            ? PopupTextRole::TopValue
            : index == slotIndex(PopupMetricSlot::GpuDedicatedMemory)
            ? PopupTextRole::CompactValue
            : PopupTextRole::LowerValue;
        test::require(SUCCEEDED(renderer.measureText(values[index], valueRole, metrics)),
                      "production DirectWrite longest-value measurement must succeed");
        if (metrics.widthIncludingTrailingWhitespace > width(metric.value)
            || metrics.height > height(metric.value)) {
            std::cerr << "value slot " << index << ": measured "
                      << metrics.widthIncludingTrailingWhitespace << 'x' << metrics.height
                      << ", available " << width(metric.value) << 'x'
                      << height(metric.value) << '\n';
        }
        test::require(metrics.widthIncludingTrailingWhitespace <= width(metric.value)
                          && metrics.height <= height(metric.value),
                      "longest capacity/rate/value text must fit its supported rectangle");

        for (const auto status : statuses) {
            test::require(SUCCEEDED(renderer.measureText(
                              status, PopupTextRole::Status, metrics)),
                          "production DirectWrite status measurement must succeed");
            test::require(metrics.widthIncludingTrailingWhitespace <= width(metric.status)
                              && metrics.height <= height(metric.status),
                          "every longest unavailable status must fit every status rectangle");
        }
    }


    DWRITE_TEXT_METRICS noGpuMetrics{};
    for (const auto slot : {
             PopupMetricSlot::GpuUsage,
             PopupMetricSlot::GpuDedicatedMemory,
         }) {
        const auto& metric = layout.metrics[slotIndex(slot)];
        test::require(SUCCEEDED(renderer.measureText(
                          L"未检测到独立显卡", PopupTextRole::Status, noGpuMetrics))
                          && noGpuMetrics.widthIncludingTrailingWhitespace
                              <= width(metric.status)
                          && noGpuMetrics.height <= height(metric.status),
                      "exact no-dGPU status must fit GPU usage and VRAM cells");
    }
}

struct BitmapPixels final {
    ComPtr<IWICBitmapLock> lock;
    UINT width = 0u;
    UINT height = 0u;
    UINT stride = 0u;
    UINT bytes = 0u;
    BYTE* data = nullptr;
};

[[nodiscard]] BitmapPixels lockPixels(IWICBitmap* bitmap, UINT width, UINT height)
{
    BitmapPixels pixels;
    pixels.width = width;
    pixels.height = height;
    WICRect rectangle{0, 0, static_cast<INT>(width), static_cast<INT>(height)};
    test::require(SUCCEEDED(bitmap->Lock(
                      &rectangle, WICBitmapLockRead, pixels.lock.GetAddressOf())),
                  "rendered WIC bitmap must support a read lock");
    test::require(SUCCEEDED(pixels.lock->GetStride(&pixels.stride))
                      && SUCCEEDED(pixels.lock->GetDataPointer(&pixels.bytes, &pixels.data))
                      && pixels.data != nullptr,
                  "rendered WIC bitmap pixels must be readable");
    return pixels;
}

[[nodiscard]] std::size_t foregroundPixels(
    const BitmapPixels& pixels,
    const D2D1_RECT_F& dipRectangle,
    UINT dpi
)
{
    const auto scaled = [dpi](float value) {
        return value * static_cast<float>(dpi)
            / static_cast<float>(USER_DEFAULT_SCREEN_DPI);
    };
    const UINT left = static_cast<UINT>((std::max)(0.0F, std::floor(scaled(dipRectangle.left))));
    const UINT top = static_cast<UINT>((std::max)(0.0F, std::floor(scaled(dipRectangle.top))));
    const UINT right = (std::min)(
        pixels.width,
        static_cast<UINT>(std::ceil(scaled(dipRectangle.right))));
    const UINT bottom = (std::min)(
        pixels.height,
        static_cast<UINT>(std::ceil(scaled(dipRectangle.bottom))));

    std::size_t count = 0u;
    for (UINT y = top; y < bottom; ++y) {
        const BYTE* row = pixels.data + (static_cast<std::size_t>(y) * pixels.stride);
        for (UINT x = left; x < right; ++x) {
            const BYTE* pixel = row + (static_cast<std::size_t>(x) * 4u);
            if (pixel[0] != 0x27u || pixel[1] != 0x18u || pixel[2] != 0x11u) {
                ++count;
            }
        }
    }
    return count;
}

void requireRegionPixels(
    const BitmapPixels& pixels,
    const PopupLayout& layout,
    UINT dpi
)
{
    test::require(foregroundPixels(pixels, layout.title, dpi) >= 8u,
                  "title rectangle must contain at least eight foreground pixels");
    for (const auto& metric : layout.metrics) {
        test::require(foregroundPixels(pixels, metric.label, dpi) >= 8u,
                      "every label rectangle must contain at least eight foreground pixels");
        test::require(foregroundPixels(pixels, metric.value, dpi) >= 8u,
                      "every value rectangle must contain at least eight foreground pixels");
        test::require(foregroundPixels(pixels, metric.status, dpi) >= 8u,
                      "every status rectangle must contain at least eight foreground pixels");
    }
}

void requireValueRegionPixels(
    const BitmapPixels& pixels,
    const PopupLayout& layout,
    UINT dpi
)
{
    test::require(foregroundPixels(pixels, layout.title, dpi) >= 8u,
                  "numeric render title must contain foreground pixels");
    for (const auto& metric : layout.metrics) {
        test::require(foregroundPixels(pixels, metric.label, dpi) >= 8u,
                      "numeric render must populate every label rectangle");
        test::require(foregroundPixels(pixels, metric.value, dpi) >= 8u,
                      "numeric render must populate every longest-value rectangle");
        const bool fixedCapability = &metric
            == &layout.metrics[slotIndex(PopupMetricSlot::GpuTemperature)];
        test::require(fixedCapability
                          ? foregroundPixels(pixels, metric.status, dpi) >= 8u
                          : foregroundPixels(pixels, metric.status, dpi) == 0u,
                      "numeric render must show only the fixed GPU temperature status");
    }
}

struct RenderSurface final {
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1RenderTarget> target;
};

[[nodiscard]] RenderSurface createRenderSurface(
    IWICImagingFactory* wicFactory,
    ID2D1Factory* d2dFactory,
    UINT pixelWidth,
    UINT pixelHeight,
    UINT dpi
)
{
    RenderSurface surface;
    test::require(SUCCEEDED(wicFactory->CreateBitmap(
                      pixelWidth,
                      pixelHeight,
                      GUID_WICPixelFormat32bppPBGRA,
                      WICBitmapCacheOnLoad,
                      surface.bitmap.GetAddressOf())),
                  "capture mode must create a DPI-sized WIC bitmap");
    const FLOAT dpiValue = static_cast<FLOAT>(dpi);
    const auto properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(
            DXGI_FORMAT_B8G8R8A8_UNORM,
            D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpiValue,
        dpiValue);
    test::require(SUCCEEDED(d2dFactory->CreateWicBitmapRenderTarget(
                      surface.bitmap.Get(), properties, surface.target.GetAddressOf())),
                  "capture mode must create a Direct2D WIC render target");
    const D2D1_SIZE_F dipSize = surface.target->GetSize();
    const float roundingTolerance = 0.5F
        * static_cast<float>(USER_DEFAULT_SCREEN_DPI)
        / static_cast<float>(dpi)
        + 0.01F;
    test::require(std::abs(dipSize.width - kPreferredWidthDip) <= roundingTolerance
                      && std::abs(dipSize.height - kPreferredHeightDip)
                          <= roundingTolerance,
                  "DPI-sized WIC target must preserve the 360 x 366 DIP viewport");
    return surface;
}

void writePng(
    IWICImagingFactory* factory,
    IWICBitmap* bitmap,
    const std::filesystem::path& path,
    UINT width,
    UINT height,
    UINT dpi
)
{
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<IPropertyBag2> properties;
    test::require(SUCCEEDED(factory->CreateStream(stream.GetAddressOf()))
                      && SUCCEEDED(stream->InitializeFromFilename(
                          path.c_str(), GENERIC_WRITE))
                      && SUCCEEDED(factory->CreateEncoder(
                          GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf()))
                      && SUCCEEDED(encoder->Initialize(
                          stream.Get(), WICBitmapEncoderNoCache))
                      && SUCCEEDED(encoder->CreateNewFrame(
                          frame.GetAddressOf(), properties.GetAddressOf()))
                      && SUCCEEDED(frame->Initialize(properties.Get()))
                      && SUCCEEDED(frame->SetSize(width, height))
                      && SUCCEEDED(frame->SetResolution(dpi, dpi))
                      && SUCCEEDED(factory->CreateFormatConverter(
                          converter.GetAddressOf()))
                      && SUCCEEDED(converter->Initialize(
                          bitmap,
                          GUID_WICPixelFormat32bppBGRA,
                          WICBitmapDitherTypeNone,
                          nullptr,
                          0.0,
                          WICBitmapPaletteTypeCustom)),
                  "WIC PNG encoder must initialize successfully");
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    test::require(SUCCEEDED(frame->SetPixelFormat(&format))
                      && format == GUID_WICPixelFormat32bppBGRA
                      && SUCCEEDED(frame->WriteSource(converter.Get(), nullptr))
                      && SUCCEEDED(frame->Commit())
                      && SUCCEEDED(encoder->Commit()),
                  "WIC capture must encode the rendered production bitmap");
}

int capturePngs(const std::filesystem::path& directory)
{
    test::require(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)),
                  "capture mode must initialize COM");
    struct ComScope final {
        ~ComScope() { CoUninitialize(); }
    } comScope;

    std::filesystem::create_directories(directory);
    D2DRenderer renderer;
    test::require(SUCCEEDED(renderer.initialize()),
                  "capture mode must initialize the production renderer");

    ComPtr<IWICImagingFactory> wicFactory;
    ComPtr<ID2D1Factory> d2dFactory;
    test::require(SUCCEEDED(CoCreateInstance(
                      CLSID_WICImagingFactory,
                      nullptr,
                      CLSCTX_INPROC_SERVER,
                      IID_PPV_ARGS(wicFactory.GetAddressOf())))
                      && SUCCEEDED(D2D1CreateFactory(
                          D2D1_FACTORY_TYPE_SINGLE_THREADED,
                          d2dFactory.GetAddressOf())),
                  "capture mode must create WIC and Direct2D factories");

    const PopupLayout layout = popupLayout();
    const MonitorDisplayState unavailableState = captureState();
    const MonitorDisplayState numericState = longestValueState();
    const MonitorDisplayState visualState = worstCaseVisualState();
    for (const UINT dpi : kCaptureDpis) {
        requireTextFits(renderer, layout);
        const UINT pixelWidth = static_cast<UINT>(scaleDip(360, dpi));
        const UINT pixelHeight = static_cast<UINT>(scaleDip(366, dpi));

        auto numericSurface = createRenderSurface(
            wicFactory.Get(), d2dFactory.Get(), pixelWidth, pixelHeight, dpi);
        test::require(SUCCEEDED(renderer.render(
                          numericSurface.target.Get(), numericState)),
                      "production render must draw the longest legal values");
        {
            const auto pixels = lockPixels(
                numericSurface.bitmap.Get(), pixelWidth, pixelHeight);
            requireValueRegionPixels(pixels, layout, dpi);
        }

        auto unavailableSurface = createRenderSurface(
            wicFactory.Get(), d2dFactory.Get(), pixelWidth, pixelHeight, dpi);
        test::require(SUCCEEDED(renderer.render(
                          unavailableSurface.target.Get(), unavailableState)),
                      "WIC and HWND paths must share the production render routine");

        {
            const auto pixels = lockPixels(
                unavailableSurface.bitmap.Get(), pixelWidth, pixelHeight);
            requireRegionPixels(pixels, layout, dpi);
        }

        auto visualSurface = createRenderSurface(
            wicFactory.Get(), d2dFactory.Get(), pixelWidth, pixelHeight, dpi);
        test::require(SUCCEEDED(renderer.render(
                          visualSurface.target.Get(), visualState)),
                      "production render must draw the complete worst-case visual state");
        {
            const auto pixels = lockPixels(
                visualSurface.bitmap.Get(), pixelWidth, pixelHeight);
            requireRegionPixels(pixels, layout, dpi);
        }

        const auto output = directory
            / (L"popup-" + std::to_wstring(dpi) + L".png");
        writePng(
            wicFactory.Get(),
            visualSurface.bitmap.Get(),
            output,
            pixelWidth,
            pixelHeight,
            dpi);
        test::require(std::filesystem::file_size(output) > 1024u,
                      "each rendered PNG must exceed 1024 bytes");
    }

    std::vector<std::wstring> names;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.is_regular_file()) {
            names.push_back(entry.path().filename().wstring());
        }
    }
    std::ranges::sort(names);
    const std::vector<std::wstring> expected{
        L"popup-120.png", L"popup-144.png", L"popup-192.png", L"popup-96.png"};
    test::require(names == expected,
                  "capture mode must write exactly the four required PNG files");
    renderer.shutdown();
    return EXIT_SUCCESS;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && std::string_view(argv[1]) == "--capture-dir") {
        return capturePngs(std::filesystem::absolute(argv[2]));
    }
    test::require(argc == 1,
                  "usage: popup_window_test [--capture-dir <directory>]");
    testPureLayoutGeometry();
    testDpiPlacementAndFallback();
    testNativeWindowLifecycleAndPreferredSize();
    return EXIT_SUCCESS;
}
