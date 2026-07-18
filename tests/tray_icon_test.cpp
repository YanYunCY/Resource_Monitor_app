#include "win32/TrayIcon.h"
#include "win32/Win32Messages.h"
#include "TestSupport.h"

#include <windows.h>

#include <cstddef>
#include <cwchar>
#include <string>
#include <vector>

namespace {

struct NotifyCall final {
    DWORD operation = 0;
    HWND owner = nullptr;
    UINT iconId = 0;
    UINT flags = 0;
    UINT callbackMessage = 0;
    HICON icon = nullptr;
    UINT version = 0;
    std::wstring tooltip;
};

class FakeNotifyIconGateway final : public resource_monitor::win32::INotifyIconGateway {
public:
    BOOL notify(DWORD operation, PNOTIFYICONDATAW data) noexcept override
    {
        NotifyCall call;
        call.operation = operation;
        call.owner = data->hWnd;
        call.iconId = data->uID;
        call.flags = data->uFlags;
        call.callbackMessage = data->uCallbackMessage;
        call.icon = data->hIcon;
        call.version = data->uVersion;
        call.tooltip = data->szTip;
        calls.push_back(std::move(call));

        if (operation == NIM_ADD && failNextAdd) {
            failNextAdd = false;
            return FALSE;
        }
        if (operation == NIM_SETVERSION && failNextSetVersion) {
            failNextSetVersion = false;
            return FALSE;
        }
        if (operation == NIM_DELETE && failNextDelete) {
            failNextDelete = false;
            return FALSE;
        }
        return TRUE;
    }

    std::vector<NotifyCall> calls;
    bool failNextAdd = false;
    bool failNextSetVersion = false;
    bool failNextDelete = false;
};

std::wstring menuText(HMENU menu, UINT position)
{
    wchar_t buffer[32]{};
    const int length = GetMenuStringW(
        menu,
        position,
        buffer,
        static_cast<int>(std::size(buffer)),
        MF_BYPOSITION
    );
    test::require(length > 0, "menu item must have text");
    return std::wstring(buffer, static_cast<std::size_t>(length));
}

void requireMenu(bool panelVisible, bool samplingStopped, const wchar_t* expectedToggleText)
{
    using namespace resource_monitor::win32;

    const HMENU menu = TrayIcon::createContextMenu(panelVisible, samplingStopped);
    test::require(menu != nullptr, "context menu creation must succeed");
    const int expectedCount = samplingStopped ? 3 : 2;
    test::require(GetMenuItemCount(menu) == expectedCount,
                  "context menu item count must match sampling state");
    test::require(GetMenuItemID(menu, 0) == kCommandTogglePanel,
                  "first menu item must be the toggle command");
    test::require(menuText(menu, 0) == expectedToggleText,
                  "toggle menu text must reflect panel visibility");
    if (samplingStopped) {
        test::require(GetMenuItemID(menu, 1) == kCommandRestartSampling,
                      "stopped menu must expose the restart command");
        test::require(menuText(menu, 1) == L"重新采样",
                      "restart command must use explicit recovery text");
    }
    const UINT exitPosition = samplingStopped ? 2U : 1U;
    test::require(GetMenuItemID(menu, exitPosition) == kCommandExit,
                  "last menu item must be the exit command");
    test::require(menuText(menu, exitPosition) == L"退出",
                  "exit menu item must use the required text");
    test::require(DestroyMenu(menu) != FALSE,
                  "test must destroy the created context menu");
}

} // namespace

int main()
{
    using namespace resource_monitor::win32;

    const HWND owner = GetDesktopWindow();
    const HICON icon = LoadIconW(nullptr, IDI_APPLICATION);
    test::require(owner != nullptr && icon != nullptr,
                  "Win32 test fixtures must be available");

    {
        FakeNotifyIconGateway gateway;
        TrayIcon tray(gateway);

        test::require(tray.add(owner, kTrayIconId, kTrayCallbackMessage,
                               icon, L"资源监视器"),
                      "add must succeed when both shell calls succeed");
        test::require(tray.added(), "successful add must set added state");
        test::require(gateway.calls.size() == 2,
                      "add must issue exactly add then set-version");
        test::require(gateway.calls[0].operation == NIM_ADD,
                      "first add call must be NIM_ADD");
        test::require(gateway.calls[1].operation == NIM_SETVERSION,
                      "second add call must be NIM_SETVERSION");
        test::require(gateway.calls[0].owner == owner
                          && gateway.calls[0].iconId == kTrayIconId
                          && gateway.calls[0].callbackMessage == kTrayCallbackMessage
                          && gateway.calls[0].icon == icon,
                      "NIM_ADD must carry the requested icon identity and callback");
        test::require((gateway.calls[0].flags
                       & (NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP))
                          == (NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP),
                      "version 4 registration must explicitly enable the standard tooltip");
        test::require(gateway.calls[0].tooltip == L"资源监视器",
                      "NIM_ADD must copy the tooltip");
        test::require(gateway.calls[1].version == NOTIFYICON_VERSION_4,
                      "NIM_SETVERSION must request version 4 behavior");

        test::require(tray.restoreAfterTaskbarCreated(),
                      "TaskbarCreated recovery must repeat successful registration");
        test::require(gateway.calls.size() == 4
                          && gateway.calls[2].operation == NIM_ADD
                          && gateway.calls[3].operation == NIM_SETVERSION,
                      "TaskbarCreated recovery must repeat NIM_ADD then NIM_SETVERSION");

        tray.remove();
        tray.remove();
        test::require(gateway.calls.size() == 5
                          && gateway.calls[4].operation == NIM_DELETE,
                      "remove must issue exactly one idempotent NIM_DELETE");
        test::require(!tray.added(), "remove must clear added state");
    }

    {
        FakeNotifyIconGateway gateway;
        gateway.failNextSetVersion = true;
        TrayIcon tray(gateway);

        test::require(!tray.add(owner, kTrayIconId, kTrayCallbackMessage,
                                icon, L"资源监视器"),
                      "add must fail when version negotiation fails");
        test::require(gateway.calls.size() == 3
                          && gateway.calls[0].operation == NIM_ADD
                          && gateway.calls[1].operation == NIM_SETVERSION
                          && gateway.calls[2].operation == NIM_DELETE,
                      "failed set-version must roll back with NIM_DELETE");
        test::require(!tray.added(), "rolled-back add must not remain added");
        tray.remove();
        test::require(gateway.calls.size() == 3,
                      "remove after rollback must not delete again");
    }

    {
        FakeNotifyIconGateway gateway;
        gateway.failNextSetVersion = true;
        gateway.failNextDelete = true;
        TrayIcon tray(gateway);

        test::require(!tray.add(owner, kTrayIconId, kTrayCallbackMessage,
                                icon, L"资源监视器"),
                      "add must fail when version negotiation and rollback fail");
        test::require(!tray.added(),
                      "cleanup-pending registration must not report fully added");

        tray.remove();
        test::require(gateway.calls.size() == 4
                          && gateway.calls[2].operation == NIM_DELETE
                          && gateway.calls[3].operation == NIM_DELETE,
                      "remove must retry a failed rollback deletion");

        test::require(tray.add(owner, kTrayIconId, kTrayCallbackMessage,
                               icon, L"资源监视器"),
                      "registration must succeed after pending cleanup completes");
    }

    {
        FakeNotifyIconGateway gateway;
        gateway.failNextSetVersion = true;
        gateway.failNextDelete = true;
        TrayIcon tray(gateway);

        test::require(!tray.add(owner, kTrayIconId, kTrayCallbackMessage,
                                icon, L"资源监视器"),
                      "cleanup-pending add setup must fail registration and rollback");
        test::require(!tray.added(),
                      "cleanup-pending state must not report fully added");

        const auto callCountBeforeRetry = gateway.calls.size();
        test::require(tray.add(owner, kTrayIconId, kTrayCallbackMessage,
                               icon, L"资源监视器"),
                      "add must clean a pending icon before registering again");
        test::require(gateway.calls.size() == callCountBeforeRetry + 3
                          && gateway.calls[callCountBeforeRetry].operation == NIM_DELETE
                          && gateway.calls[callCountBeforeRetry + 1].operation == NIM_ADD
                          && gateway.calls[callCountBeforeRetry + 2].operation == NIM_SETVERSION,
                      "cleanup-pending add must delete before add and set-version");
    }

    {
        FakeNotifyIconGateway gateway;
        TrayIcon tray(gateway);
        test::require(tray.add(owner, kTrayIconId, kTrayCallbackMessage,
                               icon, L"资源监视器"),
                      "TaskbarCreated retry setup must add the icon");
        gateway.failNextAdd = true;
        test::require(!tray.restoreAfterTaskbarCreated(),
                      "TaskbarCreated recovery must report a failed shell add");
        test::require(!tray.added(),
                      "failed TaskbarCreated recovery must remain unregistered");
        test::require(tray.restoreAfterTaskbarCreated(),
                      "TaskbarCreated recovery must be retryable");
    }

    {
        FakeNotifyIconGateway gateway;
        TrayIcon tray(gateway);
        test::require(tray.add(owner, kTrayIconId, kTrayCallbackMessage,
                               icon, L"资源监视器"),
                      "delete retry setup must add the icon");

        gateway.failNextDelete = true;
        tray.remove();
        test::require(tray.added(),
                      "failed deletion must preserve registered state for retry");
        tray.remove();
        test::require(!tray.added(),
                      "successful retry must clear registered state");
        test::require(gateway.calls.size() == 4
                          && gateway.calls[2].operation == NIM_DELETE
                          && gateway.calls[3].operation == NIM_DELETE,
                      "failed normal deletion must be retried");
    }

    {
        FakeNotifyIconGateway gateway;
        {
            TrayIcon tray(gateway);
            test::require(tray.add(owner, kTrayIconId, kTrayCallbackMessage,
                                   icon, L"资源监视器"),
                          "destructor test setup must add the icon");
        }
        test::require(gateway.calls.size() == 3
                          && gateway.calls[2].operation == NIM_DELETE,
                      "destructor must remove an added icon exactly once");
    }

    requireMenu(false, false, L"显示");
    requireMenu(true, false, L"隐藏");
    requireMenu(false, true, L"显示");
    requireMenu(true, true, L"隐藏");

    return EXIT_SUCCESS;
}
