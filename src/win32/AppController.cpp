#include "win32/AppController.h"

#include "win32/Win32Messages.h"
#include "win32/WindowsResourceCollector.h"

#include <windowsx.h>

#include <chrono>
#include <cstring>
#include <new>
#include <utility>

namespace resource_monitor::win32 {
namespace {

constexpr wchar_t kHostWindowName[] = L"Resource Monitor Host";
constexpr wchar_t kTrayTooltip[] = L"资源监视器";

bool ensureHostClass(HINSTANCE instance) noexcept
{
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = &AppController::hostWindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = smoke::kHostClassName;

    if (RegisterClassExW(&windowClass) != 0U) {
        return true;
    }
    if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    WNDCLASSEXW existing{};
    existing.cbSize = sizeof(existing);
    return GetClassInfoExW(instance, smoke::kHostClassName, &existing) != FALSE
        && existing.lpfnWndProc == &AppController::hostWindowProcedure;
}

} // namespace

int AppController::run(HINSTANCE instance, int showCommand, const wchar_t* commandLine)
{
    (void)showCommand;
    instance_ = instance;

    try {
        const smoke::ParseResult smokeArguments = smoke::parseCommandLine(commandLine);
        if (smokeArguments.status == smoke::ParseStatus::Invalid) {
            return smoke::kInvalidArgumentsExitCode;
        }
        if (smokeArguments.status == smoke::ParseStatus::Enabled) {
            smokeConfiguration_ = std::make_unique<smoke::Configuration>(
                smokeArguments.configuration
            );
        }
        if (!initialize(instance)) {
            shutdown();
            return 1;
        }
        return runMessageLoop();
    } catch (...) {
        shutdown();
        return 1;
    }
}

bool AppController::initialize(HINSTANCE instance)
{
    if (instance == nullptr || !createHostWindow(instance)) {
        return false;
    }

    if (FAILED(renderer_.initialize())) {
        return false;
    }

    popup_ = std::make_unique<PopupWindow>(
        renderer_,
        [this](PanelVisibility visibility) noexcept {
            if (lifecycle_ == Lifecycle::Running && sampling_) {
                sampling_->setForeground(usesForegroundSampling(visibility));
            }
            publishSmokeState();
        },
        [this]() noexcept {
            publishSmokeState();
        }
    );
    if (!popup_->create(instance, hostWindow_)) {
        return false;
    }

    tray_ = std::make_unique<TrayIcon>(shellGateway_);
    if (!tray_->add(
            hostWindow_,
            kTrayIconId,
            kTrayCallbackMessage,
            LoadIconW(nullptr, IDI_APPLICATION),
            kTrayTooltip)) {
        return false;
    }
    if (!initializeSmokeState()) {
        return false;
    }

    const HWND notificationWindow = hostWindow_;
    lifecycle_ = Lifecycle::Running;
    publishSmokeState();
    sampling_ = std::make_unique<SamplingCoordinator>(
        std::make_unique<WindowsResourceCollector>(
            std::make_unique<GetSystemTimesGateway>(),
            std::make_unique<GlobalMemoryStatusGateway>()
        ),
        SamplingIntervals{
            std::chrono::milliseconds(1000),
            std::chrono::milliseconds(5000)
        },
        [this, notificationWindow](Snapshot snapshot) noexcept {
            publishSnapshot(notificationWindow, std::move(snapshot));
        }
    );
    sampling_->start(false);
    return true;
}

bool AppController::createHostWindow(HINSTANCE instance)
{
    if (!ensureHostClass(instance)) {
        return false;
    }
    taskbarCreatedMessage_ = RegisterWindowMessageW(L"TaskbarCreated");
    if (taskbarCreatedMessage_ == 0U) {
        return false;
    }

    const wchar_t* windowName = smokeConfiguration_
        ? smokeConfiguration_->hostWindowName.c_str()
        : kHostWindowName;
    hostWindow_ = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        smoke::kHostClassName,
        windowName,
        WS_OVERLAPPED,
        0,
        0,
        1,
        1,
        nullptr,
        nullptr,
        instance,
        this
    );
    return hostWindow_ != nullptr && SetWindowTextW(hostWindow_, windowName) != FALSE;
}

bool AppController::initializeSmokeState()
{
    if (!smokeConfiguration_) {
        return true;
    }

    smokeMapping_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        static_cast<DWORD>(sizeof(smoke::SharedState)),
        smokeConfiguration_->mappingName.c_str()
    );
    if (smokeMapping_ == nullptr) {
        return false;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        releaseSmokeState();
        return false;
    }

    void* view = MapViewOfFile(
        smokeMapping_,
        FILE_MAP_ALL_ACCESS,
        0,
        0,
        sizeof(smoke::SharedState)
    );
    if (view == nullptr) {
        releaseSmokeState();
        return false;
    }
    smokeState_ = new (view) smoke::SharedState{};
    return true;
}

int AppController::runMessageLoop()
{
    MSG message{};
    while (true) {
        const BOOL result = GetMessageW(&message, nullptr, 0, 0);
        if (result > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
            continue;
        }
        if (result == 0) {
            return static_cast<int>(message.wParam);
        }
        requestExit();
        return 1;
    }
}

void AppController::publishSnapshot(HWND notificationWindow, Snapshot snapshot) noexcept
{
    try {
        const auto ticket = mailbox_.publish(std::move(snapshot));
        if (ticket && !PostMessageW(notificationWindow, kSnapshotReadyMessage, 0, 0)) {
            mailbox_.notificationFailed(*ticket);
        }
    } catch (...) {
    }
}

void AppController::consumeLatestSnapshot() noexcept
{
    if (lifecycle_ != Lifecycle::Running || !popup_) {
        return;
    }
    try {
        if (auto snapshot = mailbox_.takeLatest()) {
            displayState_ = MonitorDisplayState::fromSnapshot(*snapshot);
            snapshotReady_ = true;
            popup_->setDisplayState(displayState_);
            publishSmokeState();
        }
    } catch (...) {
    }
}

void AppController::publishSmokeState() noexcept
{
    if (smokeState_ == nullptr) {
        return;
    }

    InterlockedIncrement(&smokeState_->publicationSequence);
    MemoryBarrier();
    smokeState_->size = sizeof(smoke::SharedState);
    smokeState_->version = smoke::kProtocolVersion;
    smokeState_->processId = GetCurrentProcessId();
    smokeState_->trayAdded = tray_ && tray_->added() ? 1U : 0U;
    smokeState_->popupVisible = popup_ && popup_->visible() ? 1U : 0U;
    smokeState_->snapshotReady = snapshotReady_ ? 1U : 0U;
    smokeState_->popupHandle = popup_
        ? static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(popup_->handle()))
        : 0U;
    smokeState_->snapshotSequence = displayState_.sequence;
    smokeState_->paintCount = popup_ ? popup_->paintCount() : 0U;
    smoke::copyMetricText(displayState_.cpuUsage.valueText, smokeState_->cpuUsageValue);
    smoke::copyMetricText(displayState_.cpuUsage.statusText, smokeState_->cpuUsageStatus);
    smoke::copyMetricText(displayState_.memoryUsage.valueText, smokeState_->memoryUsageValue);
    smoke::copyMetricText(displayState_.memoryUsage.statusText, smokeState_->memoryUsageStatus);
    smoke::copyMetricText(
        displayState_.cpuTemperature.valueText,
        smokeState_->cpuTemperatureValue
    );
    smoke::copyMetricText(
        displayState_.cpuTemperature.statusText,
        smokeState_->cpuTemperatureStatus
    );
    MemoryBarrier();
    InterlockedIncrement(&smokeState_->publicationSequence);
}

void AppController::releaseSmokeState() noexcept
{
    if (smokeState_ != nullptr) {
        UnmapViewOfFile(smokeState_);
        smokeState_ = nullptr;
    }
    if (smokeMapping_ != nullptr) {
        CloseHandle(smokeMapping_);
        smokeMapping_ = nullptr;
    }
}

void AppController::requestExit() noexcept
{
    if (lifecycle_ == Lifecycle::ShuttingDown || lifecycle_ == Lifecycle::Destroyed) {
        return;
    }
    shutdown();
}

void AppController::shutdown() noexcept
{
    if (lifecycle_ == Lifecycle::ShuttingDown || lifecycle_ == Lifecycle::Destroyed) {
        return;
    }
    lifecycle_ = Lifecycle::ShuttingDown;

    sampling_.reset();
    publishSmokeState();
    if (tray_) {
        tray_->remove();
        publishSmokeState();
        tray_.reset();
    }
    if (popup_) {
        popup_->destroy();
        publishSmokeState();
        popup_.reset();
    }
    renderer_.shutdown();

    HWND host = hostWindow_;
    if (host != nullptr) {
        DestroyWindow(host);
    }
    lifecycle_ = Lifecycle::Destroyed;
    releaseSmokeState();
}

LRESULT CALLBACK AppController::hostWindowProcedure(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam
) noexcept
{
    AppController* self = reinterpret_cast<AppController*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = create == nullptr ? nullptr : static_cast<AppController*>(create->lpCreateParams);
        if (self == nullptr) {
            return FALSE;
        }
        self->hostWindow_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }
    if (self == nullptr) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    try {
        return self->handleHostMessage(window, message, wParam, lParam);
    } catch (...) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

LRESULT AppController::handleHostMessage(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam
) noexcept
{
    if (message == taskbarCreatedMessage_) {
        if (lifecycle_ == Lifecycle::Running && tray_) {
            static_cast<void>(tray_->restoreAfterTaskbarCreated());
            publishSmokeState();
        }
        return 0;
    }
    if (smokeConfiguration_ && wParam == smokeConfiguration_->cookie) {
        if (message == smoke::kQueryMessage) {
            publishSmokeState();
            return static_cast<LRESULT>(smoke::kProtocolVersion);
        }
        if (message == smoke::kToggleMessage) {
            if (lifecycle_ == Lifecycle::Running && popup_) {
                popup_->toggle();
                publishSmokeState();
                return TRUE;
            }
            return FALSE;
        }
        if (message == smoke::kExitMessage) {
            requestExit();
            return TRUE;
        }
    }

    switch (message) {
    case WM_CLOSE:
        requestExit();
        return 0;
    case kSnapshotReadyMessage:
        consumeLatestSnapshot();
        return 0;
    case kTrayCallbackMessage:
        if (lifecycle_ == Lifecycle::Running && tray_) {
            handleTrayEvent(wParam, lParam);
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        if (hostWindow_ == window) {
            hostWindow_ = nullptr;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

void AppController::handleTrayEvent(WPARAM wParam, LPARAM lParam) noexcept
{
    if (HIWORD(lParam) != kTrayIconId) {
        return;
    }

    const UINT event = LOWORD(lParam);
    if (event == NIN_SELECT || event == NIN_KEYSELECT) {
        if (popup_) {
            popup_->cancelPendingDeactivateHide();
            popup_->toggle();
        }
        return;
    }
    if (event == WM_CONTEXTMENU) {
        showContextMenu(wParam);
    }
    (void)wParam;
}

void AppController::showContextMenu(WPARAM wParam) noexcept
{
    if (!popup_ || !tray_) {
        return;
    }

    POINT point{
        GET_X_LPARAM(static_cast<LPARAM>(wParam)),
        GET_Y_LPARAM(static_cast<LPARAM>(wParam))
    };
    if (point.x == 0 && point.y == 0 && !GetCursorPos(&point)) {
        return;
    }

    HMENU menu = TrayIcon::createContextMenu(popup_->visible());
    if (menu == nullptr) {
        return;
    }
    SetForegroundWindow(hostWindow_);
    const UINT command = TrackPopupMenuEx(
        menu,
        TPM_RETURNCMD | TPM_RIGHTBUTTON,
        point.x,
        point.y,
        hostWindow_,
        nullptr
    );
    DestroyMenu(menu);
    PostMessageW(hostWindow_, WM_NULL, 0, 0);

    if (command == kCommandTogglePanel && popup_) {
        popup_->toggle();
    } else if (command == kCommandExit) {
        requestExit();
    }
}

} // namespace resource_monitor::win32
