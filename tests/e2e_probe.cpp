// SPDX-License-Identifier: GPL-3.0-or-later
// End-to-end probe: sensor -> renderer -> glasses swap chain.
#include "renderer.h"
#include "settings.h"
#include "tracker.h"

#include <windows.h>
#include <chrono>
#include <cstdio>
#include <thread>

using namespace nebula;

static LRESULT CALLBACK ProbeProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_CLOSE) return 0;
    return DefWindowProcW(hwnd, msg, w, l);
}

static void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

int main() {
    using SetDpiCtx = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    if (HMODULE u = GetModuleHandleW(L"user32.dll")) {
        auto setDpi = (SetDpiCtx)GetProcAddress(u, "SetProcessDpiAwarenessContext");
        if (setDpi) setDpi((DPI_AWARENESS_CONTEXT)-4);
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = ProbeProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NebulaE2EProbe";
    RegisterClassExW(&wc);
    HWND mainHwnd = CreateWindowExW(0, wc.lpszClassName, L"probe-main", WS_OVERLAPPEDWINDOW, 0, 0, 400, 300,
                                    nullptr, nullptr, wc.hInstance, nullptr);
    HWND targetHwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName,
                                      L"Nebula E2E Output", WS_POPUP, 0, 0, 1920, 1080, nullptr, nullptr,
                                      wc.hInstance, nullptr);
    if (!mainHwnd || !targetHwnd) return 1;

    Renderer renderer;
    std::wstring error;
    if (!renderer.init(mainHwnd, &error)) {
        std::fwprintf(stderr, L"renderer.init failed: %ls\n", error.c_str());
        return 2;
    }

    const auto monitors = enumerateMonitors();
    const MonitorInfo* glasses = nullptr;
    for (const auto& m : monitors) {
        if (!m.primary && m.isGlasses) { glasses = &m; break; }
    }
    if (!glasses) {
        std::wprintf(L"no glasses display found\n");
        return 3;
    }
    std::wprintf(L"glasses: %ls\n", glasses->label().c_str());
    if (!renderer.setTarget(targetHwnd, glasses, &error)) {
        std::fwprintf(stderr, L"setTarget failed: %ls\n", error.c_str());
        return 4;
    }
    std::vector<ScreenSourceSpec> specs(3);
    for (auto& spec : specs) spec.kind = ScreenSourceSpec::Kind::TestPattern;
    renderer.setSources(specs);

    Settings settings;
    settings.screenCount = 3;
    settings.aspectMode = 0;
    settings.distanceM = 2.5f;
    settings.size = 1.0f;
    settings.curvatureDeg = 30.0f;
    settings.gapM = 0.1f;

    SetWindowPos(targetHwnd, HWND_TOPMOST, glasses->desktopRect.left, glasses->desktopRect.top,
                 glasses->width, glasses->height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ShowWindow(targetHwnd, SW_SHOWNOACTIVATE);
    std::wprintf(L"target window shown, sbs=%d\n", (int)renderer.targetIsSbs());

    AirSensor sensor;
    sensor.probe(&error);
    const bool haveSensor = sensor.isHidPresent() && sensor.start(&error);
    std::wprintf(L"sensor=%d error=%ls\n", (int)haveSensor, error.c_str());

    Quat qRef;
    bool haveRef = false;
    const auto started = std::chrono::steady_clock::now();
    Quat camera = Quat::identity();
    auto last = started;

    int frames = 0;
    int failures = 0;
    while (true) {
        const auto now = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double>(now - started).count();
        if (elapsed > 8.0) break;
        float dt = std::chrono::duration<float>(now - last).count();
        last = now;
        if (dt > 0.1f) dt = 0.1f;

        pump();
        if (haveSensor) {
            SensorFrame frame = sensor.read();
            if (elapsed >= 4.0 && frame.valid && !haveRef) {
                qRef = frame.quat;
                haveRef = true;
                std::wprintf(L"sensor reference captured at %.2fs\n", elapsed);
            }
            if (haveRef && frame.valid) {
                Quat relative = (qRef.conjugate() * frame.quat).normalized();
                Quat target = airSensorCameraQuat(relative);
                const float alpha = 1.0f - std::exp(-dt / 0.014f);
                camera = Quat::slerp(camera, target, alpha);
            }
        }
        renderer.updateSources();
        if (!renderer.renderTarget(camera, settings)) {
            ++failures;
            std::fwprintf(stderr, L"renderTarget failed: %ls\n", renderer.lastError().c_str());
            break;
        }
        ++frames;
        if (elapsed > 4.0 && frames % 120 == 0) {
            SensorFrame f = haveSensor ? sensor.read() : SensorFrame{};
            std::wprintf(L"t=%.2fs frames=%d sensorValid=%d yaw=%.1f pitch=%.1f roll=%.1f cam=(%.3f %.3f %.3f %.3f)\n",
                         elapsed, frames, (int)f.valid, f.yawDeg, f.pitchDeg, f.rollDeg, camera.w, camera.x, camera.y, camera.z);
        }
    }
    std::wprintf(L"done: frames=%d failures=%d sensor=%d\n", frames, failures, (int)haveSensor);
    ShowWindow(targetHwnd, SW_HIDE);
    renderer.shutdown();
    DestroyWindow(targetHwnd);
    DestroyWindow(mainHwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    CoUninitialize();
    return failures == 0 ? 0 : 5;
}
