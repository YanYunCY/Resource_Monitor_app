#include "win32/SmokeProtocol.h"
#include "TestSupport.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <functional>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#ifndef RESOURCE_MONITOR_EXE_PATH
#error RESOURCE_MONITOR_EXE_PATH must identify ResourceMonitor.exe
#endif

namespace {

using namespace std::chrono_literals;
using resource_monitor::win32::smoke::SharedState;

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
bool waitUntil(Predicate predicate, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(20ms);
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

bool sendSmokeMessage(HWND host, UINT message, std::uint32_t cookie, LRESULT& result)
{
    DWORD_PTR rawResult = 0;
    const LRESULT sent = SendMessageTimeoutW(
        host,
        message,
        cookie,
        0,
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

} // namespace

int wmain()
{
    using namespace resource_monitor::win32;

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
            && state.snapshotReady != 0U;
    }, 5s), "application must publish its initialized first snapshot");
    test::require(isLegalCpuPresentation(state),
                  "CPU usage must be available, warming up, or temporarily unavailable");
    test::require(isLegalMemoryPresentation(state),
                  "memory usage must be available or temporarily unavailable");
    test::require(textOf(state.cpuTemperatureValue) == L"—",
                  "unsupported temperature must render as an em dash");
    test::require(textOf(state.cpuTemperatureStatus) == L"不支持",
                  "unsupported temperature must retain its explicit status");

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
    test::require(countProcessThreads(processInfo.dwProcessId) == initialThreadCount,
                  "repeated toggles must not grow the process thread count");
    test::require(processWindows(processInfo.dwProcessId) == initialWindows,
                  "repeated toggles must not create replacement top-level windows");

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
