// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"

#include <windows.h>
#include <shellapi.h>
#include <string>

namespace {

std::wstring argToWide(const wchar_t* arg) { return arg ? std::wstring(arg) : std::wstring(); }

void enablePerMonitorDpi() {
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    auto setCtx = (SetProcessDpiAwarenessContextFn)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
    if (setCtx) {
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
        if (setCtx((DPI_AWARENESS_CONTEXT)-4)) return;
    }
    SetProcessDPIAware();
}

} // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    enablePerMonitorDpi();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    std::wstring screenshotPath;
    int screenshotPreset = 0;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (std::wstring(argv[i]) == L"--ui-screenshot" && i + 1 < argc) {
                screenshotPath = argToWide(argv[++i]);
            } else if (std::wstring(argv[i]) == L"--ui-screenshot-float") {
                screenshotPreset = 1;
            } else if (std::wstring(argv[i]) == L"--ui-screenshot-icon") {
                screenshotPreset = 2;
            }
        }
        LocalFree(argv);
    }

    nebula::App app;
    int rc = 0;
    if (!app.init(instance, screenshotPath, screenshotPreset)) {
        rc = 1;
    } else {
        rc = app.run();
        app.shutdown();
    }
    CoUninitialize();
    return rc;
}
