// SPDX-License-Identifier: GPL-3.0-or-later
#include "monitor.h"
#include <windows.h>
#include <cstdio>
int main() {
    using SetDpiCtx = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    using GetDpiWindow = UINT(WINAPI*)(HWND);
    using GetDpiSystem = UINT(WINAPI*)();
    auto user32 = GetModuleHandleW(L"user32.dll");
    auto setCtx = (SetDpiCtx)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
    auto getWin = (GetDpiWindow)GetProcAddress(user32, "GetDpiForWindow");
    auto getSys = (GetDpiSystem)GetProcAddress(user32, "GetDpiForSystem");
    BOOL ok = setCtx ? setCtx((DPI_AWARENESS_CONTEXT)-4) : FALSE;
    std::wprintf(L"dpiCtxSet=%d systemDpi=%u\n", (int)ok, getSys ? getSys() : 0);
    WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"NebulaDpiProbe";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"probe", WS_OVERLAPPEDWINDOW, 100, 100, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
    std::wprintf(L"windowDpi=%u\n", hwnd && getWin ? getWin(hwnd) : 0);
    RECT wr{}; if (hwnd) GetWindowRect(hwnd, &wr);
    std::wprintf(L"windowRect=%ld,%ld %ldx%ld\n", wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top);
    std::wprintf(L"screen=%dx%d\n", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    std::wstring error;
    auto monitors = nebula::enumerateMonitors(&error);
    std::wprintf(L"monitors: %zu %ls\n", monitors.size(), error.c_str());
    for (const auto& m : monitors) {
        std::wprintf(L"[%d] %ls\n", m.index, m.label().c_str());
    }
    for (const auto& m : monitors) {
        std::wprintf(L"modes for %ls:\n", m.deviceName.c_str());
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        int lastW = -1, lastH = -1, lastHz = -1;
        for (int i = 0; EnumDisplaySettingsW(m.deviceName.c_str(), i, &dm); ++i) {
            if (dm.dmBitsPerPel != 32) continue;
            if (dm.dmPelsWidth == lastW && dm.dmPelsHeight == lastH && dm.dmDisplayFrequency == lastHz) continue;
            lastW = (int)dm.dmPelsWidth; lastH = (int)dm.dmPelsHeight; lastHz = (int)dm.dmDisplayFrequency;
            std::wprintf(L"  %dx%d @ %dHz\n", lastW, lastH, lastHz);
        }
    }
    if (hwnd) DestroyWindow(hwnd);
    return 0;
}

