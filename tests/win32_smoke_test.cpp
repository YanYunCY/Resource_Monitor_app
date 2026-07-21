#include "win32/SmokeProtocol.h"
#include "win32/Win32Messages.h"
#include "TestSupport.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <functional>
#include <limits>
#include <regex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#ifndef RESOURCE_MONITOR_EXE_PATH
#error RESOURCE_MONITOR_EXE_PATH must identify ResourceMonitor.exe
#endif

namespace {

using namespace std::chrono_literals;
using resource_monitor::win32::smoke::SharedState;

struct SharedStateV4Prefix final {
    alignas(4) volatile LONG publicationSequence = 0;
    std::uint32_t size = sizeof(SharedStateV4Prefix);
    std::uint32_t version = 4U;
    std::uint32_t processId = 0U;
    std::uint32_t trayAdded = 0U;
    std::uint32_t popupVisible = 0U;
    std::uint32_t snapshotReady = 0U;
    std::uint32_t samplingStopped = 0U;
    std::uint64_t popupHandle = 0U;
    std::uint64_t samplingGeneration = 0U;
    std::uint64_t snapshotSequence = 0U;
    std::uint64_t paintCount = 0U;
    std::array<wchar_t, 32> cpuUsageValue{};
    std::array<wchar_t, 32> cpuUsageStatus{};
    std::array<wchar_t, 32> memoryUsageValue{};
    std::array<wchar_t, 32> memoryUsageStatus{};
    std::array<wchar_t, 32> cpuTemperatureValue{};
    std::array<wchar_t, 32> cpuTemperatureStatus{};
    std::array<wchar_t, 32> systemDiskCapacityValue{};
    std::array<wchar_t, 32> systemDiskCapacityStatus{};
    std::array<wchar_t, 32> diskReadRateValue{};
    std::array<wchar_t, 32> diskReadRateStatus{};
    std::array<wchar_t, 32> diskWriteRateValue{};
    std::array<wchar_t, 32> diskWriteRateStatus{};
    std::array<wchar_t, 32> networkReceiveRateValue{};
    std::array<wchar_t, 32> networkReceiveRateStatus{};
    std::array<wchar_t, 32> networkSendRateValue{};
    std::array<wchar_t, 32> networkSendRateStatus{};
};

static_assert(resource_monitor::win32::smoke::kProtocolVersion == 5U);
static_assert(sizeof(void*) == 8U);
static_assert(sizeof(wchar_t) == 2U);
static_assert(std::is_standard_layout_v<SharedState>);
static_assert(std::is_standard_layout_v<SharedStateV4Prefix>);
static_assert(sizeof(SharedStateV4Prefix) == 1088U);
static_assert(sizeof(SharedState) == 1344U);
static_assert(offsetof(SharedState, publicationSequence) == 0U);
static_assert(offsetof(SharedState, size) == 4U);
static_assert(offsetof(SharedState, version) == 8U);
static_assert(offsetof(SharedState, processId) == 12U);
static_assert(offsetof(SharedState, trayAdded) == 16U);
static_assert(offsetof(SharedState, popupVisible) == 20U);
static_assert(offsetof(SharedState, snapshotReady) == 24U);
static_assert(offsetof(SharedState, samplingStopped) == 28U);
static_assert(offsetof(SharedState, popupHandle) == 32U);
static_assert(offsetof(SharedState, samplingGeneration) == 40U);
static_assert(offsetof(SharedState, snapshotSequence) == 48U);
static_assert(offsetof(SharedState, paintCount) == 56U);
static_assert(offsetof(SharedState, cpuUsageValue) == 64U);
static_assert(offsetof(SharedState, cpuUsageStatus) == 128U);
static_assert(offsetof(SharedState, memoryUsageValue) == 192U);
static_assert(offsetof(SharedState, memoryUsageStatus) == 256U);
static_assert(offsetof(SharedState, cpuTemperatureValue) == 320U);
static_assert(offsetof(SharedState, cpuTemperatureStatus) == 384U);
static_assert(offsetof(SharedState, systemDiskCapacityValue) == 448U);
static_assert(offsetof(SharedState, systemDiskCapacityStatus) == 512U);
static_assert(offsetof(SharedState, diskReadRateValue) == 576U);
static_assert(offsetof(SharedState, diskReadRateStatus) == 640U);
static_assert(offsetof(SharedState, diskWriteRateValue) == 704U);
static_assert(offsetof(SharedState, diskWriteRateStatus) == 768U);
static_assert(offsetof(SharedState, networkReceiveRateValue) == 832U);
static_assert(offsetof(SharedState, networkReceiveRateStatus) == 896U);
static_assert(offsetof(SharedState, networkSendRateValue) == 960U);
static_assert(offsetof(SharedState, networkSendRateStatus) == 1024U);
static_assert(offsetof(SharedState, gpuUsageValue) == 1088U);
static_assert(offsetof(SharedState, gpuUsageStatus) == 1152U);
static_assert(offsetof(SharedState, gpuDedicatedMemoryValue) == 1216U);
static_assert(offsetof(SharedState, gpuDedicatedMemoryStatus) == 1280U);

#define REQUIRE_V4_PREFIX_OFFSET(field) \
    static_assert(offsetof(SharedState, field) == offsetof(SharedStateV4Prefix, field))
REQUIRE_V4_PREFIX_OFFSET(publicationSequence);
REQUIRE_V4_PREFIX_OFFSET(size);
REQUIRE_V4_PREFIX_OFFSET(version);
REQUIRE_V4_PREFIX_OFFSET(processId);
REQUIRE_V4_PREFIX_OFFSET(trayAdded);
REQUIRE_V4_PREFIX_OFFSET(popupVisible);
REQUIRE_V4_PREFIX_OFFSET(snapshotReady);
REQUIRE_V4_PREFIX_OFFSET(samplingStopped);
REQUIRE_V4_PREFIX_OFFSET(popupHandle);
REQUIRE_V4_PREFIX_OFFSET(samplingGeneration);
REQUIRE_V4_PREFIX_OFFSET(snapshotSequence);
REQUIRE_V4_PREFIX_OFFSET(paintCount);
REQUIRE_V4_PREFIX_OFFSET(cpuUsageValue);
REQUIRE_V4_PREFIX_OFFSET(cpuUsageStatus);
REQUIRE_V4_PREFIX_OFFSET(memoryUsageValue);
REQUIRE_V4_PREFIX_OFFSET(memoryUsageStatus);
REQUIRE_V4_PREFIX_OFFSET(cpuTemperatureValue);
REQUIRE_V4_PREFIX_OFFSET(cpuTemperatureStatus);
REQUIRE_V4_PREFIX_OFFSET(systemDiskCapacityValue);
REQUIRE_V4_PREFIX_OFFSET(systemDiskCapacityStatus);
REQUIRE_V4_PREFIX_OFFSET(diskReadRateValue);
REQUIRE_V4_PREFIX_OFFSET(diskReadRateStatus);
REQUIRE_V4_PREFIX_OFFSET(diskWriteRateValue);
REQUIRE_V4_PREFIX_OFFSET(diskWriteRateStatus);
REQUIRE_V4_PREFIX_OFFSET(networkReceiveRateValue);
REQUIRE_V4_PREFIX_OFFSET(networkReceiveRateStatus);
REQUIRE_V4_PREFIX_OFFSET(networkSendRateValue);
REQUIRE_V4_PREFIX_OFFSET(networkSendRateStatus);
#undef REQUIRE_V4_PREFIX_OFFSET

class Handle final {
public:
    Handle() = default;
    explicit Handle(HANDLE handle) noexcept : handle_(handle) {}
    ~Handle() { reset(); }

    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    Handle(Handle&& other) noexcept : handle_(other.release()) {}
    Handle& operator=(Handle&& other) noexcept
    {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    [[nodiscard]] HANDLE get() const noexcept { return handle_; }
    [[nodiscard]] explicit operator bool() const noexcept
    {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

    HANDLE release() noexcept
    {
        HANDLE handle = handle_;
        handle_ = nullptr;
        return handle;
    }

    void reset(HANDLE handle = nullptr) noexcept
    {
        if (*this) {
            CloseHandle(handle_);
        }
        handle_ = handle;
    }

private:
    HANDLE handle_ = nullptr;
};

class MappedState final {
public:
    ~MappedState()
    {
        if (state_ != nullptr) {
            UnmapViewOfFile(state_);
        }
    }

    [[nodiscard]] bool open(const std::wstring& name)
    {
        mapping_.reset(OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str()));
        if (!mapping_) {
            return false;
        }
        state_ = static_cast<const SharedState*>(MapViewOfFile(
            mapping_.get(),
            FILE_MAP_READ,
            0,
            0,
            sizeof(SharedState)
        ));
        return state_ != nullptr;
    }

    [[nodiscard]] bool read(SharedState& destination) const noexcept
    {
        if (state_ == nullptr) {
            return false;
        }
        for (int attempt = 0; attempt < 20; ++attempt) {
            const LONG before = state_->publicationSequence;
            if ((before & 1L) != 0L) {
                YieldProcessor();
                continue;
            }
            MemoryBarrier();
            std::memcpy(&destination, state_, sizeof(destination));
            MemoryBarrier();
            const LONG after = state_->publicationSequence;
            if (before == after && (after & 1L) == 0L) {
                return true;
            }
        }
        return false;
    }

private:
    Handle mapping_;
    const SharedState* state_ = nullptr;
};

struct WindowSearch final {
    DWORD processId = 0U;
    std::wstring title;
    HWND result = nullptr;
};

BOOL CALLBACK findHostWindow(HWND window, LPARAM parameter)
{
    auto& search = *reinterpret_cast<WindowSearch*>(parameter);
    DWORD processId = 0U;
    GetWindowThreadProcessId(window, &processId);
    if (processId != search.processId) {
        return TRUE;
    }

    std::array<wchar_t, 128> className{};
    std::array<wchar_t, 128> title{};
    GetClassNameW(window, className.data(), static_cast<int>(className.size()));
    GetWindowTextW(window, title.data(), static_cast<int>(title.size()));
    if (std::wstring_view(className.data())
            == resource_monitor::win32::smoke::kHostClassName
        && std::wstring_view(title.data()) == search.title) {
        search.result = window;
        return FALSE;
    }
    return TRUE;
}

template <typename Predicate>
bool waitUntil(
    Predicate predicate,
    std::chrono::milliseconds timeout,
    std::chrono::milliseconds pollInterval = 20ms
)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(pollInterval);
    } while (std::chrono::steady_clock::now() < deadline);
    return predicate();
}

std::wstring quoteArgument(std::wstring_view argument)
{
    std::wstring quoted = L"\"";
    quoted.append(argument);
    quoted.push_back(L'\"');
    return quoted;
}

std::wstring createToken()
{
    wchar_t buffer[33]{};
    const unsigned long long value =
        (static_cast<unsigned long long>(GetCurrentProcessId()) << 32U)
        ^ static_cast<unsigned long long>(GetTickCount64());
    _snwprintf_s(buffer, _countof(buffer), _TRUNCATE, L"%016llX", value);
    return buffer;
}

bool sendSmokeMessage(
    HWND host,
    UINT message,
    std::uint32_t cookie,
    LRESULT& result,
    LPARAM parameter = 0
)
{
    DWORD_PTR rawResult = 0;
    const LRESULT sent = SendMessageTimeoutW(
        host,
        message,
        cookie,
        parameter,
        SMTO_ABORTIFHUNG | SMTO_BLOCK,
        1000,
        &rawResult
    );
    result = static_cast<LRESULT>(rawResult);
    return sent != 0;
}

std::size_t countProcessThreads(DWORD processId)
{
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
    test::require(static_cast<bool>(snapshot), "thread snapshot must be available");

    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    std::size_t count = 0U;
    if (Thread32First(snapshot.get(), &entry)) {
        do {
            if (entry.th32OwnerProcessID == processId) {
                ++count;
            }
        } while (Thread32Next(snapshot.get(), &entry));
    }
    return count;
}

BOOL CALLBACK collectProcessWindows(HWND window, LPARAM parameter)
{
    auto& pair = *reinterpret_cast<std::pair<DWORD, std::vector<HWND>>*>(parameter);
    DWORD processId = 0U;
    GetWindowThreadProcessId(window, &processId);
    if (processId == pair.first) {
        pair.second.push_back(window);
    }
    return TRUE;
}

std::vector<HWND> processWindows(DWORD processId)
{
    std::pair<DWORD, std::vector<HWND>> state{processId, {}};
    EnumWindows(&collectProcessWindows, reinterpret_cast<LPARAM>(&state));
    std::sort(state.second.begin(), state.second.end());
    return state.second;
}

std::wstring textOf(const std::array<wchar_t,
                    resource_monitor::win32::smoke::kMetricTextLength>& text)
{
    return std::wstring(text.data());
}

bool isLegalCpuPresentation(const SharedState& state)
{
    const std::wstring value = textOf(state.cpuUsageValue);
    const std::wstring status = textOf(state.cpuUsageStatus);
    return (value.ends_with(L"%") && status.empty())
        || (value == L"—" && (status == L"正在准备" || status == L"暂时不可用"));
}

bool isLegalMemoryPresentation(const SharedState& state)
{
    const std::wstring value = textOf(state.memoryUsageValue);
    const std::wstring status = textOf(state.memoryUsageStatus);
    return (value.ends_with(L"%") && status.empty())
        || (value == L"—" && status == L"暂时不可用");
}

bool isExplicitUnavailable(std::wstring_view value, std::wstring_view status)
{
    static constexpr std::array<std::wstring_view, 7> statuses{
        L"正在准备",
        L"不支持",
        L"未检测到",
        L"权限不足",
        L"暂时不可用",
        L"超时",
        L"数据已过期",
    };
    return value == L"—" && std::ranges::find(statuses, status) != statuses.end();
}

bool isExplicitGpuUnavailable(std::wstring_view value, std::wstring_view status)
{
    return (isExplicitUnavailable(value, status) && status != L"未检测到")
        || (value == L"—" && status == L"未检测到独立显卡");
}

bool isLegalGpuUsagePresentation(const SharedState& state)
{
    static const std::wregex grammar(LR"(^(0|[1-9][0-9]?|100)%$)");
    const std::wstring value = textOf(state.gpuUsageValue);
    const std::wstring status = textOf(state.gpuUsageStatus);
    return (std::regex_match(value, grammar) && status.empty())
        || isExplicitGpuUnavailable(value, status);
}

bool isLegalGpuMemoryPresentation(const SharedState& state)
{
    static const std::wregex grammar(
        LR"(^[0-9]+([.][0-9])? / [0-9]+([.][0-9])? (B|KiB|MiB|GiB|TiB|PiB|EiB)$)"
    );
    const std::wstring value = textOf(state.gpuDedicatedMemoryValue);
    const std::wstring status = textOf(state.gpuDedicatedMemoryStatus);
    return (std::regex_match(value, grammar) && status.empty())
        || isExplicitGpuUnavailable(value, status);
}

bool isLegalCapacityPresentation(const SharedState& state)
{
    static const std::wregex grammar(
        LR"(^[0-9]+([.][0-9])? / [0-9]+([.][0-9])? (B|KiB|MiB|GiB|TiB|PiB|EiB)$)"
    );
    const std::wstring value = textOf(state.systemDiskCapacityValue);
    const std::wstring status = textOf(state.systemDiskCapacityStatus);
    return (std::regex_match(value, grammar) && status.empty())
        || (isExplicitUnavailable(value, status) && status != L"正在准备");
}

bool isLegalRatePresentation(
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& valueField,
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& statusField
)
{
    static const std::wregex grammar(
        LR"(^[0-9]+([.][0-9])? (B|KiB|MiB|GiB)/s$)"
    );
    const std::wstring value = textOf(valueField);
    const std::wstring status = textOf(statusField);
    return (std::regex_match(value, grammar) && status.empty())
        || isExplicitUnavailable(value, status);
}

bool isAtomicRatePair(
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& leftValue,
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& leftStatus,
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& rightValue,
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& rightStatus
)
{
    if (!isLegalRatePresentation(leftValue, leftStatus)
        || !isLegalRatePresentation(rightValue, rightStatus)) {
        return false;
    }
    const std::wstring leftStatusText = textOf(leftStatus);
    const std::wstring rightStatusText = textOf(rightStatus);
    return leftStatusText.empty() == rightStatusText.empty()
        && (leftStatusText.empty() || leftStatusText == rightStatusText);
}

bool hasLegalGpuTelemetry(const SharedState& state)
{
    const bool usageNoGpu = textOf(state.gpuUsageValue) == L"—"
        && textOf(state.gpuUsageStatus) == L"未检测到独立显卡";
    const bool memoryNoGpu = textOf(state.gpuDedicatedMemoryValue) == L"—"
        && textOf(state.gpuDedicatedMemoryStatus) == L"未检测到独立显卡";
    return usageNoGpu == memoryNoGpu
        && isLegalGpuUsagePresentation(state)
        && isLegalGpuMemoryPresentation(state);
}

bool hasLegalTelemetry(const SharedState& state)
{
    return hasLegalGpuTelemetry(state)
        && isLegalCapacityPresentation(state)
        && isAtomicRatePair(
            state.diskReadRateValue,
            state.diskReadRateStatus,
            state.diskWriteRateValue,
            state.diskWriteRateStatus)
        && isAtomicRatePair(
            state.networkReceiveRateValue,
            state.networkReceiveRateStatus,
            state.networkSendRateValue,
            state.networkSendRateStatus);
}

bool isFirstFreshRatePair(
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& leftValue,
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& leftStatus,
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& rightValue,
    const std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength>& rightStatus,
    bool permitIdleZero
)
{
    if (!isAtomicRatePair(leftValue, leftStatus, rightValue, rightStatus)) {
        return false;
    }
    const std::wstring status = textOf(leftStatus);
    if (!status.empty()) {
        return status == L"正在准备" || status == L"不支持"
            || status == L"未检测到" || status == L"权限不足"
            || status == L"暂时不可用";
    }
    return permitIdleZero && textOf(leftValue) == L"0 B/s"
        && textOf(rightValue) == L"0 B/s";
}

bool hasStoppedDynamicMetrics(const SharedState& state)
{
    return textOf(state.cpuUsageValue) == L"—"
        && textOf(state.cpuUsageStatus) == L"采样已停止"
        && textOf(state.memoryUsageValue) == L"—"
        && textOf(state.memoryUsageStatus) == L"采样已停止"
        && textOf(state.systemDiskCapacityValue) == L"—"
        && textOf(state.systemDiskCapacityStatus) == L"采样已停止"
        && textOf(state.diskReadRateValue) == L"—"
        && textOf(state.diskReadRateStatus) == L"采样已停止"
        && textOf(state.diskWriteRateValue) == L"—"
        && textOf(state.diskWriteRateStatus) == L"采样已停止"
        && textOf(state.networkReceiveRateValue) == L"—"
        && textOf(state.networkReceiveRateStatus) == L"采样已停止"
        && textOf(state.networkSendRateValue) == L"—"
        && textOf(state.networkSendRateStatus) == L"采样已停止"
        && textOf(state.gpuUsageValue) == L"—"
        && textOf(state.gpuUsageStatus) == L"采样已停止"
        && textOf(state.gpuDedicatedMemoryValue) == L"—"
        && textOf(state.gpuDedicatedMemoryStatus) == L"采样已停止";
}

struct GpuDisplayBuffers final {
    std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength> usageValue;
    std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength> usageStatus;
    std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength> memoryValue;
    std::array<wchar_t, resource_monitor::win32::smoke::kMetricTextLength> memoryStatus;

    bool operator==(const GpuDisplayBuffers&) const = default;
};

GpuDisplayBuffers gpuDisplayBuffers(const SharedState& state)
{
    return {
        state.gpuUsageValue,
        state.gpuUsageStatus,
        state.gpuDedicatedMemoryValue,
        state.gpuDedicatedMemoryStatus,
    };
}

void testGpuPresentationGrammar()
{
    SharedState state;
    const auto setGpu = [&](std::wstring_view usage, std::wstring_view usageStatus,
                            std::wstring_view memory, std::wstring_view memoryStatus) {
        resource_monitor::win32::smoke::copyMetricText(usage, state.gpuUsageValue);
        resource_monitor::win32::smoke::copyMetricText(usageStatus, state.gpuUsageStatus);
        resource_monitor::win32::smoke::copyMetricText(
            memory, state.gpuDedicatedMemoryValue);
        resource_monitor::win32::smoke::copyMetricText(
            memoryStatus, state.gpuDedicatedMemoryStatus);
    };

    setGpu(L"0%", L"", L"0 / 8 GiB", L"");
    test::require(isLegalGpuUsagePresentation(state)
                      && isLegalGpuMemoryPresentation(state),
                  "real-zero GPU presentations must be legal");
    setGpu(L"100%", L"", L"1023.9 / 1023.9 GiB", L"");
    test::require(isLegalGpuUsagePresentation(state)
                      && isLegalGpuMemoryPresentation(state),
                  "maximum legal GPU presentations must pass their grammar");
    setGpu(L"—", L"未检测到独立显卡", L"—", L"未检测到独立显卡");
    test::require(isLegalGpuUsagePresentation(state)
                      && isLegalGpuMemoryPresentation(state),
                  "the exact no-dGPU presentation must be legal");
    setGpu(L"—", L"未检测到", L"—", L"未检测到");
    test::require(!isLegalGpuUsagePresentation(state)
                      && !isLegalGpuMemoryPresentation(state),
                  "generic NotPresent text must not pass for discrete-GPU fields");
    setGpu(L"—", L"未检测到独立显卡", L"0 / 8 GiB", L"");
    test::require(!hasLegalGpuTelemetry(state),
                  "no-dGPU status must be exact and atomic across both GPU pairs");

    for (const std::wstring_view invalid : {L"-1%", L"101%", L"NaN%"}) {
        setGpu(invalid, L"", L"0 / 8 GiB", L"");
        test::require(!isLegalGpuUsagePresentation(state),
                      "negative, NaN, and over-100 GPU text must be rejected");
    }
    for (const std::wstring_view invalid : {
             L"-1 / 8 GiB", L"NaN / 8 GiB", L"9 / -8 GiB"}) {
        setGpu(L"0%", L"", invalid, L"");
        test::require(!isLegalGpuMemoryPresentation(state),
                      "negative and NaN GPU capacity text must be rejected");
    }
}

void testDisplayMetricPublicationMapping()
{
    resource_monitor::MonitorDisplayState display;
    display.cpuUsage = {L"cpu-value", L"cpu-status"};
    display.memoryUsage = {L"memory-value", L"memory-status"};
    display.cpuTemperature = {L"temperature-value", L"temperature-status"};
    display.systemDiskCapacity = {L"capacity-value", L"capacity-status"};
    display.diskReadRate = {L"disk-read-value", L"disk-read-status"};
    display.diskWriteRate = {L"disk-write-value", L"disk-write-status"};
    display.networkReceiveRate = {L"network-receive-value", L"network-receive-status"};
    display.networkSendRate = {L"network-send-value", L"network-send-status"};
    display.gpuUsage = {L"gpu-usage-value", L"gpu-usage-status"};
    display.gpuDedicatedMemory = {L"gpu-memory-value", L"gpu-memory-status"};

    SharedState state;
    resource_monitor::win32::smoke::copyDisplayMetrics(display, state);
    test::require(textOf(state.cpuUsageValue) == L"cpu-value"
                      && textOf(state.cpuUsageStatus) == L"cpu-status"
                      && textOf(state.memoryUsageValue) == L"memory-value"
                      && textOf(state.memoryUsageStatus) == L"memory-status"
                      && textOf(state.cpuTemperatureValue) == L"temperature-value"
                      && textOf(state.cpuTemperatureStatus) == L"temperature-status"
                      && textOf(state.systemDiskCapacityValue) == L"capacity-value"
                      && textOf(state.systemDiskCapacityStatus) == L"capacity-status"
                      && textOf(state.diskReadRateValue) == L"disk-read-value"
                      && textOf(state.diskReadRateStatus) == L"disk-read-status"
                      && textOf(state.diskWriteRateValue) == L"disk-write-value"
                      && textOf(state.diskWriteRateStatus) == L"disk-write-status"
                      && textOf(state.networkReceiveRateValue) == L"network-receive-value"
                      && textOf(state.networkReceiveRateStatus) == L"network-receive-status"
                      && textOf(state.networkSendRateValue) == L"network-send-value"
                      && textOf(state.networkSendRateStatus) == L"network-send-status"
                      && textOf(state.gpuUsageValue) == L"gpu-usage-value"
                      && textOf(state.gpuUsageStatus) == L"gpu-usage-status"
                      && textOf(state.gpuDedicatedMemoryValue) == L"gpu-memory-value"
                      && textOf(state.gpuDedicatedMemoryStatus) == L"gpu-memory-status",
                  "production display publication must preserve every unique field mapping");
}

} // namespace

int wmain()
{
    using namespace resource_monitor::win32;

    testDisplayMetricPublicationMapping();
    testGpuPresentationGrammar();

    test::require(smoke::parseCommandLine(L"").status == smoke::ParseStatus::Disabled,
                  "normal startup must leave smoke protocol disabled");
    test::require(smoke::parseCommandLine(
                      L"--smoke-test --smoke-token=0123ABCD"
                  ).status == smoke::ParseStatus::Enabled,
                  "valid smoke arguments must enable the protocol");
    test::require(smoke::parseCommandLine(
                      L"--smoke-test --smoke-token=not-valid"
                  ).status == smoke::ParseStatus::Invalid,
                  "non-hex smoke tokens must be rejected");
    test::require(smoke::parseCommandLine(
                      L"--smoke-test --smoke-token=1 --smoke-token=2"
                  ).status == smoke::ParseStatus::Invalid,
                  "duplicate smoke tokens must be rejected");

    Handle job(CreateJobObjectW(nullptr, nullptr));
    test::require(static_cast<bool>(job),
                  "smoke test must create a cleanup Job Object");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    test::require(SetInformationJobObject(
                      job.get(),
                      JobObjectExtendedLimitInformation,
                      &limits,
                      sizeof(limits)) != FALSE,
                  "cleanup Job Object must terminate child processes on close");

    const std::wstring token = createToken();
    const std::wstring mappingName = smoke::makeMappingName(token);
    const std::wstring hostTitle = smoke::makeHostWindowName(token);
    const std::uint32_t cookie = smoke::deriveCookie(token);
    std::wstring commandLine = quoteArgument(RESOURCE_MONITOR_EXE_PATH);
    commandLine.append(L" --smoke-test --smoke-token=");
    commandLine.append(token);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION processInfo{};
    test::require(CreateProcessW(
                      nullptr,
                      commandLine.data(),
                      nullptr,
                      nullptr,
                      FALSE,
                      CREATE_SUSPENDED,
                      nullptr,
                      nullptr,
                      &startup,
                      &processInfo) != FALSE,
                  "smoke test must launch ResourceMonitor.exe");

    Handle process(processInfo.hProcess);
    Handle primaryThread(processInfo.hThread);
    test::require(AssignProcessToJobObject(job.get(), process.get()) != FALSE,
                  "ResourceMonitor must enter the cleanup Job Object");
    test::require(ResumeThread(primaryThread.get()) != std::numeric_limits<DWORD>::max(),
                  "ResourceMonitor primary thread must resume");

    HWND host = nullptr;
    test::require(waitUntil([&] {
        WindowSearch search{processInfo.dwProcessId, hostTitle, nullptr};
        EnumWindows(&findHostWindow, reinterpret_cast<LPARAM>(&search));
        host = search.result;
        return host != nullptr;
    }, 5s), "smoke host window must be discoverable by token and PID");

    LRESULT messageResult = 0;
    test::require(sendSmokeMessage(host, smoke::kQueryMessage, cookie, messageResult)
                      && messageResult == smoke::kProtocolVersion,
                  "smoke host must answer a versioned authenticated query");
    const std::uint32_t wrongCookie = cookie == (std::numeric_limits<std::uint32_t>::max)()
        ? cookie - 1U
        : cookie + 1U;
    test::require(sendSmokeMessage(host, smoke::kQueryMessage, wrongCookie, messageResult)
                      && messageResult == 0,
                  "smoke host must reject a query with the wrong cookie");

    MappedState mapped;
    test::require(waitUntil([&] { return mapped.open(mappingName); }, 2s),
                  "smoke shared state must become available");

    SharedState state{};
    test::require(waitUntil([&] {
        return mapped.read(state)
            && state.size == sizeof(SharedState)
            && state.version == smoke::kProtocolVersion
            && state.processId == processInfo.dwProcessId
            && state.trayAdded != 0U
            && state.popupHandle != 0U
            && state.popupVisible == 0U
            && state.snapshotReady != 0U
            && state.samplingGeneration != 0U
            && state.samplingStopped == 0U;
    }, 5s), "application must publish its initialized first snapshot");
    test::require(isLegalCpuPresentation(state),
                  "CPU usage must be available, warming up, or temporarily unavailable");
    test::require(isLegalMemoryPresentation(state),
                  "memory usage must be available or temporarily unavailable");
    test::require(textOf(state.cpuTemperatureValue) == L"—",
                  "unsupported temperature must render as an em dash");
    test::require(textOf(state.cpuTemperatureStatus) == L"不支持",
                  "unsupported temperature must retain its explicit status");
    test::require(hasLegalTelemetry(state),
                  "GPU, capacity, disk, and network fields must publish legal presentations");

    const GpuDisplayBuffers beforeWrongQuery = gpuDisplayBuffers(state);
    test::require(sendSmokeMessage(host, smoke::kQueryMessage, wrongCookie, messageResult)
                      && messageResult == 0,
                  "wrong-cookie query must remain rejected after GPU publication");
    SharedState afterWrongQuery{};
    test::require(mapped.read(afterWrongQuery)
                      && gpuDisplayBuffers(afterWrongQuery) == beforeWrongQuery,
                  "wrong-cookie query must leave all GPU buffers byte-identical");

    test::require(sendSmokeMessage(host, smoke::kToggleMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "smoke toggle must show the popup");
    test::require(waitUntil([&] {
        return mapped.read(state) && state.popupVisible != 0U && state.paintCount > 0U;
    }, 3s), "shown popup must become visible and paint");

    test::require(sendSmokeMessage(host, smoke::kToggleMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "smoke toggle must hide the popup");
    test::require(waitUntil([&] {
        return mapped.read(state) && state.popupVisible == 0U;
    }, 2s), "popup must report hidden after its second toggle");
    const std::uint64_t hiddenPaintCount = state.paintCount;
    std::this_thread::sleep_for(1200ms);
    test::require(sendSmokeMessage(host, smoke::kQueryMessage, cookie, messageResult),
                  "hidden state query must remain responsive");
    test::require(mapped.read(state) && state.paintCount == hiddenPaintCount,
                  "hidden popup must not continuously repaint");

    test::require(sendSmokeMessage(host, smoke::kToggleMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "resource baseline warmup must show the latest complete telemetry");
    test::require(waitUntil([&] {
        return mapped.read(state)
            && state.popupVisible != 0U
            && state.paintCount > hiddenPaintCount;
    }, 2s), "resource baseline warmup must complete a visible paint");
    test::require(sendSmokeMessage(host, smoke::kToggleMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "resource baseline warmup must restore the hidden state");
    test::require(waitUntil([&] {
        return mapped.read(state) && state.popupVisible == 0U;
    }, 2s), "resource baseline warmup must finish hidden");

    const std::size_t initialThreadCount = countProcessThreads(processInfo.dwProcessId);
    const std::vector<HWND> initialWindows = processWindows(processInfo.dwProcessId);
    for (int toggle = 0; toggle < 50; ++toggle) {
        test::require(sendSmokeMessage(host, smoke::kToggleMessage, cookie, messageResult)
                          && messageResult == TRUE,
                      "repeated popup toggle must remain responsive");
    }
    test::require(sendSmokeMessage(host, smoke::kQueryMessage, cookie, messageResult),
                  "state query after repeated toggles must remain responsive");
    test::require(waitUntil([&] {
        return mapped.read(state) && state.popupVisible == 0U;
    }, 2s), "an even number of repeated toggles must finish hidden");
    test::require(waitUntil([&] {
        return countProcessThreads(processInfo.dwProcessId) <= initialThreadCount;
    }, 2s), "repeated toggles must not sustain process thread growth");
    test::require(processWindows(processInfo.dwProcessId) == initialWindows,
                  "repeated toggles must not create replacement top-level windows");

    const std::uint64_t paintBeforeFailureFlow = state.paintCount;
    test::require(sendSmokeMessage(host, smoke::kToggleMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "failure flow must explicitly show the popup");
    test::require(waitUntil([&] {
        return mapped.read(state)
            && state.popupVisible != 0U
            && state.paintCount > paintBeforeFailureFlow;
    }, 3s), "failure flow popup must become visible and paint");

    test::require(sendSmokeMessage(host, smoke::kQueryMessage, cookie, messageResult),
                  "running state query before fault injection must succeed");
    test::require(mapped.read(state)
                      && state.samplingGeneration != 0U
                      && state.samplingStopped == 0U,
                  "running state must expose a non-zero sampling generation");
    const std::uint64_t runningGeneration = state.samplingGeneration;
    const std::uint64_t sequenceBeforeWrongFault = state.snapshotSequence;

    test::require(sendSmokeMessage(host, smoke::kRestartMessage, cookie, messageResult)
                      && messageResult == FALSE,
                  "authenticated restart must be rejected while running");
    test::require(sendSmokeMessage(
                      host,
                      kSamplingFailedMessage,
                      static_cast<std::uint32_t>(runningGeneration),
                      messageResult)
                      && messageResult == FALSE,
                  "an external wakeup without pending failure truth must be ignored");
    const GpuDisplayBuffers beforeWrongFault = gpuDisplayBuffers(state);
    test::require(sendSmokeMessage(host, smoke::kFaultMessage, wrongCookie, messageResult)
                      && messageResult == FALSE,
                  "wrong-cookie sampling fault must be rejected");
    SharedState afterWrongFault{};
    test::require(mapped.read(afterWrongFault)
                      && gpuDisplayBuffers(afterWrongFault) == beforeWrongFault,
                  "wrong-cookie fault must leave all GPU buffers byte-identical");
    test::require(waitUntil([&] {
        return mapped.read(state)
            && state.samplingGeneration == runningGeneration
            && state.samplingStopped == 0U
            && state.snapshotSequence != sequenceBeforeWrongFault;
    }, 2800ms), "wrong-cookie fault must leave foreground sampling active");

    test::require(sendSmokeMessage(host, smoke::kFaultMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "authenticated sampling fault must be accepted while running");
    test::require(sendSmokeMessage(host, smoke::kQueryMessage, cookie, messageResult)
                      && messageResult == smoke::kProtocolVersion,
                  "query must consume a no-wakeup pending sampling failure");
    test::require(waitUntil([&] {
        return mapped.read(state)
            && state.samplingGeneration == runningGeneration
            && state.samplingStopped != 0U
            && hasStoppedDynamicMetrics(state);
    }, 2s), "faulted sampling must publish an exact stopped presentation");
    const std::uint64_t stoppedSequence = state.snapshotSequence;
    test::require(textOf(state.cpuTemperatureValue) == L"—"
                      && textOf(state.cpuTemperatureStatus) == L"不支持",
                  "sampling failure must preserve temperature capability status");

    std::this_thread::sleep_for(1200ms);
    test::require(sendSmokeMessage(host, smoke::kQueryMessage, cookie, messageResult),
                  "stopped latch query must remain responsive");
    test::require(mapped.read(state)
                      && state.samplingGeneration == runningGeneration
                      && state.samplingStopped != 0U
                      && state.snapshotSequence == stoppedSequence
                      && hasStoppedDynamicMetrics(state),
                  "stopped presentation must remain stable beyond one foreground interval");

    test::require(sendSmokeMessage(host, smoke::kToggleMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "popup must hide after sampling stops");
    test::require(waitUntil([&] {
        return mapped.read(state) && state.popupVisible == 0U;
    }, 2s), "stopped popup must report hidden");
    const std::uint64_t stoppedPaintCount = state.paintCount;
    test::require(sendSmokeMessage(host, smoke::kToggleMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "popup must show after sampling stops");
    test::require(waitUntil([&] {
        return mapped.read(state)
            && state.popupVisible != 0U
            && state.paintCount > stoppedPaintCount;
    }, 3s), "stopped popup must remain paintable");

    const GpuDisplayBuffers beforeWrongRestart = gpuDisplayBuffers(state);
    test::require(sendSmokeMessage(host, smoke::kRestartMessage, wrongCookie, messageResult)
                      && messageResult == FALSE,
                  "wrong-cookie restart must be rejected");
    test::require(sendSmokeMessage(host, smoke::kQueryMessage, cookie, messageResult),
                  "state query after rejected restart must succeed");
    test::require(mapped.read(state)
                      && state.samplingGeneration == runningGeneration
                      && state.samplingStopped != 0U
                      && state.snapshotSequence == stoppedSequence
                      && gpuDisplayBuffers(state) == beforeWrongRestart,
                  "wrong-cookie restart must not change stopped sampling state");

    LRESULT stoppedTimestamp = 0;
    test::require(sendSmokeMessage(
                      host,
                      smoke::kSnapshotTimestampMessage,
                      cookie,
                      stoppedTimestamp,
                      static_cast<LPARAM>(stoppedSequence))
                      && stoppedTimestamp != 0,
                  "stopped state must retain the timestamp of its last real Snapshot");

    test::require(sendSmokeMessage(host, smoke::kRestartMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "authenticated restart must be accepted while stopped");
    test::require(waitUntil([&] {
        return mapped.read(state)
            && state.samplingGeneration != 0U
            && state.samplingGeneration != runningGeneration
            && state.samplingStopped == 0U
            && state.popupVisible != 0U
            && state.snapshotReady != 0U
            && state.snapshotSequence == 0U;
    }, 2800ms, 1ms),
                  "restart must expose the sequence-zero fresh foreground snapshot");
    test::require(isLegalCpuPresentation(state),
                  "restarted CPU must publish a legal fresh presentation");
    test::require(state.snapshotSequence == 0U,
                  "the first Snapshot of a restarted generation must have sequence zero");
    LRESULT restartedTimestamp = 0;
    test::require(sendSmokeMessage(
                      host,
                      smoke::kSnapshotTimestampMessage,
                      cookie,
                      restartedTimestamp,
                      static_cast<LPARAM>(state.snapshotSequence))
                      && restartedTimestamp != 0
                      && restartedTimestamp != stoppedTimestamp,
                  "restart must expose a timestamp owned by its first new-generation Snapshot");
    test::require(isLegalMemoryPresentation(state),
                  "restarted memory must publish a legal fresh presentation");
    test::require(textOf(state.cpuTemperatureValue) == L"—"
                      && textOf(state.cpuTemperatureStatus) == L"不支持",
                  "restart first frame must preserve temperature capability status");
    test::require(isLegalCapacityPresentation(state),
                  "restart first frame must publish legal system-disk capacity");
    const bool noDiscreteGpu = textOf(state.gpuUsageValue) == L"—"
        && textOf(state.gpuUsageStatus) == L"未检测到独立显卡";
    if (noDiscreteGpu) {
        test::require(textOf(state.gpuDedicatedMemoryValue) == L"—"
                          && textOf(state.gpuDedicatedMemoryStatus)
                              == L"未检测到独立显卡",
                      "no-dGPU restart must publish both exact GPU NotPresent pairs");
    } else {
        test::require(textOf(state.gpuUsageValue) == L"—"
                          && textOf(state.gpuUsageStatus) == L"正在准备",
                      "dGPU restart must warm usage instead of carrying availability");
        test::require(isLegalGpuMemoryPresentation(state),
                      "dGPU restart must publish a legal fresh dedicated-memory pair");
    }
    test::require(isFirstFreshRatePair(
                      state.diskReadRateValue,
                      state.diskReadRateStatus,
                      state.diskWriteRateValue,
                      state.diskWriteRateStatus,
                      false),
                  "restart first disk pair must warm or expose an explicit host failure");
    test::require(isFirstFreshRatePair(
                      state.networkReceiveRateValue,
                      state.networkReceiveRateStatus,
                      state.networkSendRateValue,
                      state.networkSendRateStatus,
                      true),
                  "restart first network pair may additionally publish truthful idle zero");
    const std::uint64_t restartedGeneration = state.samplingGeneration;
    const std::uint64_t firstRestartSequence = state.snapshotSequence;
    test::require(waitUntil([&] {
        return mapped.read(state)
            && state.samplingGeneration == restartedGeneration
            && state.samplingStopped == 0U
            && state.popupVisible != 0U
            && state.snapshotSequence > firstRestartSequence;
    }, 2800ms), "restart must continue with a second fresh foreground snapshot");
    test::require(isLegalCpuPresentation(state)
                      && isLegalMemoryPresentation(state)
                      && hasLegalTelemetry(state),
                  "restart second fresh frame must keep every telemetry presentation legal");
    test::require(textOf(state.cpuTemperatureValue) == L"—"
                      && textOf(state.cpuTemperatureStatus) == L"不支持",
                  "restart second frame must preserve temperature capability status");

    test::require(sendSmokeMessage(host, smoke::kExitMessage, cookie, messageResult)
                      && messageResult == TRUE,
                  "smoke exit command must be accepted");
    test::require(WaitForSingleObject(process.get(), 5'000) == WAIT_OBJECT_0,
                  "ResourceMonitor must exit within the smoke timeout");
    DWORD exitCode = 1U;
    test::require(GetExitCodeProcess(process.get(), &exitCode) != FALSE
                      && exitCode == 0U,
                  "ResourceMonitor smoke process must exit successfully");

    return EXIT_SUCCESS;
}
