// SPDX-License-Identifier: GPL-3.0-or-later
// Headless-ish renderer smoke test. It creates a hidden window, renders the
// virtual-screen scene with the built-in test patterns, and writes BMP files.
#include "renderer.h"
#include "settings.h"
#include "monitor.h"

#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>

using namespace nebula;

static LRESULT CALLBACK TestWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static std::wstring utf8ToWide(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 0) return {};
    std::wstring w((size_t)(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
}

static bool save(Renderer& r, const std::wstring& path) {
    std::wstring error;
    if (!r.savePreviewBmp(path, &error)) {
        std::fwprintf(stderr, L"save failed: %ls\n", error.c_str());
        return false;
    }
    std::wprintf(L"wrote %ls\n", path.c_str());
    return true;
}

int main(int argc, char** argv) {
    std::wstring outDir = L"selftest";
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--out") {
            outDir = utf8ToWide(argv[i + 1]);
        }
    }
    CreateDirectoryW(outDir.c_str(), nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = TestWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NebulaSelfTestWindow";
    if (!RegisterClassExW(&wc)) return 2;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"selftest", WS_OVERLAPPEDWINDOW,
                                0, 0, 1280, 720, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) return 3;

    Renderer renderer;
    std::wstring error;
    if (!renderer.init(hwnd, &error)) {
        std::fwprintf(stderr, L"renderer.init failed: %ls\n", error.c_str());
        return 4;
    }

    Settings s;
    s.screenCount = 3;
    s.aspectMode = 0;
    s.distanceM = 2.5f;
    s.size = 1.0f;
    s.curvatureDeg = 0.0f;
    s.gapM = 0.1f;

    std::vector<ScreenSourceSpec> specs(3);
    for (auto& spec : specs) spec.kind = ScreenSourceSpec::Kind::TestPattern;
    renderer.setSources(specs);

    if (!renderer.renderPreview(1600, 900, Quat::identity(), s)) {
        std::wprintf(L"renderPreview 1 failed\n");
        return 5;
    }
    if (!save(renderer, outDir + L"\\3screens-flat.bmp")) return 6;

    s.curvatureDeg = 60.0f;
    const Quat yawLeft = simulatorCameraQuat(18.0f, -3.0f, 4.0f);
    if (!renderer.renderPreview(1600, 900, yawLeft, s)) return 7;
    if (!save(renderer, outDir + L"\\3screens-curved-yaw.bmp")) return 8;

    s.screenCount = 1;
    s.aspectMode = 2;
    s.curvatureDeg = 20.0f;
    s.size = 1.3f;
    s.distanceM = 2.2f;
    if (!renderer.renderPreview(1600, 900, Quat::identity(), s)) return 9;
    if (!save(renderer, outDir + L"\\ultrawide-32x9.bmp")) return 10;

    // Solid black input source on one of three curved screens.
    s.screenCount = 3;
    s.aspectMode = 0;
    s.curvatureDeg = 20.0f;
    s.distanceM = 2.5f;
    s.size = 1.0f;
    s.gapM = 0.1f;
    std::vector<ScreenSourceSpec> blackSpecs(3);
    for (auto& spec : blackSpecs) spec.kind = ScreenSourceSpec::Kind::TestPattern;
    blackSpecs[1].kind = ScreenSourceSpec::Kind::Black;
    renderer.setSources(blackSpecs);
    if (!renderer.renderPreview(1600, 900, Quat::identity(), s)) return 13;
    if (!save(renderer, outDir + L"\\3screens-black.bmp")) return 14;

    // Optional live mirror test: capture the primary display through the same
    // GDI path used by the application.
    if (argc > 1 && std::string(argv[1]) == "--live") {
        std::wstring mErr;
        auto monitors = enumerateMonitors(&mErr);
        const MonitorInfo* primary = nullptr;
        for (const auto& m : monitors) if (m.primary) primary = &m;
        if (!primary && !monitors.empty()) primary = &monitors[0];
        if (primary) {
            renderer.setSources({ScreenSourceSpec{ScreenSourceSpec::Kind::Monitor, *primary}});
            renderer.updateSources();
            s = Settings{};
            s.screenCount = 1;
            s.distanceM = 2.5f;
            s.size = 1.0f;
            if (!renderer.renderPreview(1600, 900, Quat::identity(), s)) return 11;
            if (!save(renderer, outDir + L"\\live-capture.bmp")) return 12;
            std::fwprintf(stdout, L"captured primary: %ls (%dx%d)\n", primary->label().c_str(), primary->width, primary->height);
        }
    }

    renderer.shutdown();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}

