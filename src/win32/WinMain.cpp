#include "win32/AppController.h"
#include "win32/SmokeProtocol.h"

#include <windows.h>

int APIENTRY wWinMain(
    HINSTANCE instance,
    HINSTANCE,
    PWSTR commandLine,
    int showCommand
)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool comInitialized = SUCCEEDED(comResult);
    if (FAILED(comResult)) {
        MessageBoxW(nullptr, L"无法初始化 COM。", L"Resource Monitor", MB_OK | MB_ICONERROR);
        return 1;
    }

    int exitCode = 1;
    try {
        resource_monitor::win32::AppController controller;
        exitCode = controller.run(instance, showCommand, commandLine);
        if (exitCode != 0
            && exitCode != resource_monitor::win32::smoke::kInvalidArgumentsExitCode) {
            MessageBoxW(nullptr, L"应用初始化或运行失败。", L"Resource Monitor", MB_OK | MB_ICONERROR);
        }
    } catch (...) {
        MessageBoxW(nullptr, L"应用初始化失败。", L"Resource Monitor", MB_OK | MB_ICONERROR);
        exitCode = 1;
    }

    if (comInitialized) {
        CoUninitialize();
    }
    return exitCode;
}
