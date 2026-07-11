#include "win32/D2DRenderer.h"
#include "win32/PopupWindow.h"
#include "TestSupport.h"

#include <windows.h>

#include <cstdlib>
#include <vector>

int main()
{
    using namespace resource_monitor;
    using namespace resource_monitor::win32;

    D2DRenderer renderer;
    std::vector<PanelVisibility> visibilityChanges;
    PopupWindow popup(renderer, [&](PanelVisibility visibility) {
        visibilityChanges.push_back(visibility);
    });

    const HINSTANCE instance = GetModuleHandleW(nullptr);
    const HWND owner = GetDesktopWindow();
    test::require(instance != nullptr && owner != nullptr,
                  "Win32 popup test fixtures must be available");
    test::require(popup.create(instance, owner),
                  "popup must create successfully");

    popup.showNearWorkArea();
    const HWND popupHandle = popup.handle();
    test::require(popupHandle != nullptr && IsWindow(popupHandle) != FALSE,
                  "showing popup must preserve a valid HWND");
    test::require(popup.visible(),
                  "popup must report visible after showing");

    static_cast<void>(SendMessageW(popupHandle, WM_CLOSE, 0, 0));

    test::require(IsWindow(popupHandle) != FALSE,
                  "WM_CLOSE must hide the reusable popup instead of destroying it");
    test::require(popup.handle() == popupHandle,
                  "WM_CLOSE must preserve the popup handle for later tray toggles");
    test::require(!popup.visible(),
                  "WM_CLOSE must leave the popup hidden");
    test::require(!visibilityChanges.empty()
                      && visibilityChanges.back() == PanelVisibility::Hidden,
                  "WM_CLOSE must report the hidden visibility transition");

    popup.destroy();
    test::require(IsWindow(popupHandle) == FALSE,
                  "explicit destroy must release the popup HWND");
    test::require(popup.handle() == nullptr,
                  "explicit destroy must clear the popup handle");

    return EXIT_SUCCESS;
}
