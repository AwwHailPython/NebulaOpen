// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "chinese_glyphs.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

#include <d3d11.h>
#include <mmsystem.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace nebula {
namespace {

App* g_app = nullptr;
bool g_useChinese = true;
constexpr int kAppIconResource = 101;

const ImU32 kColAccent = IM_COL32(74, 214, 230, 255);
const ImU32 kColText = IM_COL32(233, 241, 252, 255);
const ImU32 kColMuted = IM_COL32(133, 153, 180, 255);
const ImU32 kColFaint = IM_COL32(83, 103, 130, 255);
const ImU32 kColPanel = IM_COL32(13, 21, 35, 242);
const ImU32 kColPanelBorder = IM_COL32(36, 54, 83, 255);
const ImU32 kColGood = IM_COL32(98, 224, 155, 255);
const ImU32 kColWarn = IM_COL32(255, 183, 92, 255);
const ImU32 kColDanger = IM_COL32(255, 112, 125, 255);

constexpr float kDriftCalibrationSeconds = 3.0f;
constexpr float kDriftCalibrationMinSeconds = 2.0f;
constexpr float kDriftCalibrationMaxRateDeg = 15.0f;
constexpr float kDriftCalibrationMaxInterval = 0.25f;

constexpr float kSensorSmoothingTau = 0.014f;
constexpr float kSimulatorSmoothingTau = 0.022f;
constexpr float kMaxStabilizationExtraTau = 0.16f;

const char* tr(const char* zh, const char* en) { return g_useChinese ? zh : en; }

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

std::wstring shortDeviceName(std::wstring deviceName) {
    const size_t p = deviceName.find_last_of(L'\\');
    if (p != std::wstring::npos && p + 1 < deviceName.size()) deviceName = deviceName.substr(p + 1);
    return deviceName;
}

std::string monitorShortLabel(const MonitorInfo& m) {
    std::wstring s = m.friendlyName + L" · " + shortDeviceName(m.deviceName);
    if (m.isVirtual) s += L" · VDD";
    return wideToUtf8(s);
}

ImVec4 color4(ImU32 c) {
    return ImVec4(((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f, ((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
                  ((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f, ((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f);
}

enum HotkeyActionIndex : int {
    kHotkeyRecenter = 0,
    kHotkeyToggleSession = 1,
    kHotkeyDriftCalibration = 2,
    kHotkeyActionCount = 3,
};

constexpr int kHotkeyModAlt = 1;
constexpr int kHotkeyModCtrl = 2;
constexpr int kHotkeyModShift = 4;
constexpr int kHotkeyModWin = 8;

const char* hotkeyActionLabel(int action) {
    static const char* const zh[] = {"视角归中", "投影开关", "漂移校准"};
    static const char* const en[] = {"Recenter", "Projection", "Drift"};
    if (action < 0 || action >= kHotkeyActionCount) return "";
    return g_useChinese ? zh[action] : en[action];
}

bool isFunctionKey(int vk) { return vk >= VK_F1 && vk <= VK_F24; }

bool isSupportedHotkeyKey(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return true;
    if (isFunctionKey(vk)) return true;
    switch (vk) {
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
    case VK_HOME: case VK_END: case VK_INSERT: case VK_DELETE:
    case VK_PRIOR: case VK_NEXT: case VK_SPACE: case VK_TAB:
    case VK_RETURN: case VK_BACK:
        return true;
    default:
        return false;
    }
}

std::string hotkeyKeyLabel(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, (char)vk);
    if (isFunctionKey(vk)) return "F" + std::to_string(vk - VK_F1 + 1);
    switch (vk) {
    case VK_LEFT: return "Left";
    case VK_RIGHT: return "Right";
    case VK_UP: return "Up";
    case VK_DOWN: return "Down";
    case VK_HOME: return "Home";
    case VK_END: return "End";
    case VK_INSERT: return "Insert";
    case VK_DELETE: return "Delete";
    case VK_PRIOR: return "PgUp";
    case VK_NEXT: return "PgDn";
    case VK_SPACE: return "Space";
    case VK_TAB: return "Tab";
    case VK_RETURN: return "Enter";
    case VK_BACK: return "Backspace";
    default: return "?";
    }
}

std::string formatHotkey(int mods, int vk) {
    if (vk == 0) return {};
    std::string result;
    auto add = [&](const char* part) {
        if (!result.empty()) result += "+";
        result += part;
    };
    if (mods & kHotkeyModCtrl) add("Ctrl");
    if (mods & kHotkeyModAlt) add("Alt");
    if (mods & kHotkeyModShift) add("Shift");
    if (mods & kHotkeyModWin) add("Win");
    add(hotkeyKeyLabel(vk).c_str());
    return result;
}

bool validHotkeyCombination(int mods, int vk) {
    if (vk == 0) return true;
    if (!isSupportedHotkeyKey(vk)) return false;
    if (mods == 0 && !isFunctionKey(vk)) return false;
    return true;
}

RECT defaultFloatingWindowRect(float scale) {
    const float s = std::max(0.5f, scale);
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    const int margin = (int)std::lround(16.0f * s);
    int width = (int)std::lround(400.0f * s);
    int height = (int)std::lround(720.0f * s);
    const int workW = work.right - work.left;
    const int workH = work.bottom - work.top;
    if (workW > margin * 2) width = std::min(width, workW - margin * 2);
    if (workH > margin * 2) height = std::min(height, workH - margin * 2);
    RECT r{};
    r.left = work.right - width - margin;
    r.top = work.top + margin;
    r.right = r.left + width;
    r.bottom = r.top + height;
    return r;
}

bool floatingRectUsable(const RECT& r) {
    return (r.right - r.left) >= 200 && (r.bottom - r.top) >= 200 &&
           MonitorFromRect(&r, MONITOR_DEFAULTTONULL) != nullptr;
}

std::wstring describeHotkeyRegistrationError(DWORD code) {
    if (code == ERROR_HOTKEY_ALREADY_REGISTERED) {
        return utf8ToWide(tr("快捷键已被其他程序占用", "Hotkey is already in use by another program"));
    }
    char buf[128]{};
    snprintf(buf, sizeof(buf), "%s (%lu)", tr("注册快捷键失败", "Hotkey registration failed"), (unsigned long)code);
    return utf8ToWide(buf);
}

void drawRoundedTextButtonStyle(bool selected, float scale) {
    (void)scale;
    if (selected) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.46f, 0.54f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.57f, 0.66f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.26f, 0.68f, 0.78f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.080f, 0.120f, 0.195f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.115f, 0.175f, 0.275f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.15f, 0.23f, 0.34f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, color4(kColText));
    }
}

void popButtonStyle() { ImGui::PopStyleColor(4); }

LRESULT CALLBACK targetWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CLOSE: return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    default: return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

LRESULT CALLBACK App::windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_app && g_app->preHandleMessage(hwnd, msg, wParam, lParam)) return 0;
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) return TRUE;
    if (g_app) return g_app->handleMessage(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

float App::computeUiScale() const {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    using GetDpiForSystemFn = UINT(WINAPI*)();
    static GetDpiForWindowFn getForWindow = (GetDpiForWindowFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    static GetDpiForSystemFn getForSystem = (GetDpiForSystemFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem");
    UINT dpi = 96;
    // System DPI represents the primary monitor. The control UI is always
    // placed there, and GetDpiForWindow can report stale values while the
    // window is still hidden.
    if (getForSystem) dpi = getForSystem();
    else if (getForWindow && mainHwnd_) dpi = getForWindow(mainHwnd_);
    else {
        HDC dc = GetDC(nullptr);
        if (dc) {
            dpi = (UINT)GetDeviceCaps(dc, LOGPIXELSY);
            ReleaseDC(nullptr, dc);
        }
    }
    if (dpi < 72) dpi = 96;
    return std::max(1.0f, std::min(3.0f, (float)dpi / 96.0f));
}

bool App::createWindows() {
    HINSTANCE instance = instance_;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &App::windowProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(kAppIconResource));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(kAppIconResource), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"NebulaWindowsAppMain";
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    WNDCLASSEXW tc{};
    tc.cbSize = sizeof(tc);
    tc.style = CS_HREDRAW | CS_VREDRAW;
    tc.lpfnWndProc = targetWindowProc;
    tc.hInstance = instance;
    tc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    tc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    tc.lpszClassName = L"NebulaWindowsAppTarget";
    if (!RegisterClassExW(&tc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    // Create first, then ask Windows for the DPI of the monitor the window is
    // actually on. Using the system DPI here can disagree with per-window DPI
    // on mixed-DPI systems and leaves the UI over-scaled.
    const DWORD style = WS_OVERLAPPEDWINDOW;
    RECT initial{0, 0, 1280, 840};
    AdjustWindowRectEx(&initial, style, FALSE, 0);
    mainHwnd_ = CreateWindowExW(0, wc.lpszClassName, L"Nebula Open for Windows", style,
                                CW_USEDEFAULT, CW_USEDEFAULT, initial.right - initial.left,
                                initial.bottom - initial.top, nullptr, nullptr, instance, nullptr);
    if (!mainHwnd_) return false;

    // Keep the control UI on the primary display (never on the glasses). Move
    // there before evaluating DPI so the scale matches the monitor we use.
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi)) {
        mi.rcWork = RECT{0, 0, 1920, 1080};
    }
    {
        const int w0 = initial.right - initial.left;
        const int h0 = initial.bottom - initial.top;
        const int x0 = (int)mi.rcWork.left + std::max(0, ((int)(mi.rcWork.right - mi.rcWork.left) - w0) / 2);
        const int y0 = (int)mi.rcWork.top + std::max(0, ((int)(mi.rcWork.bottom - mi.rcWork.top) - h0) / 2);
        SetWindowPos(mainHwnd_, nullptr, x0, y0, w0, h0, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    uiScale_ = computeUiScale();
    const int workW = mi.rcWork.right - mi.rcWork.left;
    const int workH = mi.rcWork.bottom - mi.rcWork.top;

    int clientW = (int)(1420.0f * uiScale_ + 0.5f);
    int clientH = (int)(960.0f * uiScale_ + 0.5f);
    const int maxClientW = std::max(800, workW - (int)(80.0f * uiScale_));
    const int maxClientH = std::max(560, workH - (int)(80.0f * uiScale_));
    clientW = std::min(clientW, maxClientW);
    clientH = std::min(clientH, maxClientH);
    clientW = std::max(clientW, 960);
    clientH = std::max(clientH, 640);

    RECT rc{0, 0, clientW, clientH};
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    const int winW = rc.right - rc.left;
    const int winH = rc.bottom - rc.top;
    const int x = mi.rcWork.left + std::max(0, (workW - winW) / 2);
    const int y = mi.rcWork.top + std::max(0, (workH - winH) / 2);
    SetWindowPos(mainHwnd_, nullptr, x, y, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);

    targetHwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, tc.lpszClassName,
                                  L"Nebula Output", WS_POPUP, 0, 0, 1920, 1080, nullptr, nullptr, instance, nullptr);
    if (!targetHwnd_) return false;
    return true;
}
void App::initializeStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 12.0f;
    style.FrameRounding = 8.0f;
    style.PopupRounding = 10.0f;
    style.GrabRounding = 8.0f;
    style.ScrollbarRounding = 8.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.PopupBorderSize = 1.0f;
    style.WindowPadding = ImVec2(0.0f, 0.0f);
    style.FramePadding = ImVec2(11.0f, 7.0f);
    style.ItemSpacing = ImVec2(10.0f, 8.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    style.ScrollbarSize = 11.0f;
    style.GrabMinSize = 11.0f;
    style.SeparatorTextBorderSize = 1.0f;
    style.ScaleAllSizes(uiScale_);

    style.Colors[ImGuiCol_Text] = color4(kColText);
    style.Colors[ImGuiCol_TextDisabled] = color4(kColFaint);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.030f, 0.045f, 0.070f, 1.0f);
    style.Colors[ImGuiCol_ChildBg] = color4(kColPanel);
    style.Colors[ImGuiCol_PopupBg] = ImVec4(0.050f, 0.075f, 0.115f, 0.98f);
    style.Colors[ImGuiCol_Border] = color4(kColPanelBorder);
    style.Colors[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.070f, 0.105f, 0.165f, 1.0f);
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.105f, 0.155f, 0.235f, 1.0f);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.135f, 0.215f, 0.320f, 1.0f);
    style.Colors[ImGuiCol_TitleBg] = color4(kColPanel);
    style.Colors[ImGuiCol_TitleBgActive] = color4(kColPanel);
    style.Colors[ImGuiCol_MenuBarBg] = color4(kColPanel);
    style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.16f, 0.24f, 0.35f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.22f, 0.33f, 0.47f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.28f, 0.43f, 0.60f, 1.0f);
    style.Colors[ImGuiCol_CheckMark] = color4(kColAccent);
    style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.29f, 0.82f, 0.88f, 1.0f);
    style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.46f, 0.92f, 0.96f, 1.0f);
    style.Colors[ImGuiCol_Button] = ImVec4(0.080f, 0.120f, 0.195f, 1.0f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.115f, 0.175f, 0.275f, 1.0f);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.15f, 0.23f, 0.34f, 1.0f);
    style.Colors[ImGuiCol_Header] = ImVec4(0.11f, 0.22f, 0.30f, 1.0f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.15f, 0.31f, 0.41f, 1.0f);
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.19f, 0.38f, 0.50f, 1.0f);
    style.Colors[ImGuiCol_Separator] = ImVec4(0.12f, 0.18f, 0.27f, 1.0f);
    style.Colors[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_NavHighlight] = color4(kColAccent);
    style.Colors[ImGuiCol_TextSelectedBg] = ImVec4(0.16f, 0.39f, 0.48f, 0.65f);
}

void App::loadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
    builder.AddText(kUiGlyphsUtf8);
    // ImGui 1.91 keeps a pointer to the glyph range list until the atlas is
    // built, so this storage must outlive loadFonts().
    glyphRanges_.clear();
    builder.BuildRanges(&glyphRanges_);

    const wchar_t* candidates[] = {
        L"C:\\Windows\\Fonts\\msyh.ttc",
        L"C:\\Windows\\Fonts\\msyh.ttf",
        L"C:\\Windows\\Fonts\\simhei.ttf",
        L"C:\\Windows\\Fonts\\simsun.ttc",
        L"C:\\Windows\\Fonts\\Deng.ttf",
    };
    for (const wchar_t* path : candidates) {
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) continue;
        const std::string utf8 = wideToUtf8(path);
        ImFont* font = io.Fonts->AddFontFromFileTTF(utf8.c_str(), 16.0f * uiScale_, nullptr, glyphRanges_.Data);
        if (font) {
            g_useChinese = true;
            return;
        }
    }
    ImFontConfig cfg;
    cfg.SizePixels = 16.0f * uiScale_;
    io.Fonts->AddFontDefault(&cfg);
    g_useChinese = false;
}

void App::initializeImGui() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    ImGui_ImplWin32_Init(mainHwnd_);
    ImGui_ImplDX11_Init(renderer_.device(), renderer_.context());
    initializeStyle();
    loadFonts();
    io.Fonts->Build();
    imGuiReady_ = true;
}

bool App::init(HINSTANCE instance, const std::wstring& screenshotPath, int screenshotPreset) {
    g_app = this;
    instance_ = instance;
    screenshotMode_ = !screenshotPath.empty();
    screenshotPreset_ = screenshotPreset;
    screenshotPath_ = screenshotPath;
    loadSettings(settings_);
    if (screenshotMode_) {
        settings_.targetKey.clear();
        settings_.trackerMode = (int)TrackerMode::Simulator;
        settings_.screenCount = 3;
        settings_.aspectMode = 0;
        settings_.distanceM = 2.5f;
        settings_.size = 1.0f;
        settings_.curvatureDeg = 20.0f;
        settings_.gapM = 0.1f;
        settings_.outputRefreshHz = 0;
        forceTestPatterns_ = true;
        for (auto& k : settings_.sourceKeys) k = L"__pattern__";
    }

    if (!createWindows()) {
        MessageBoxW(nullptr, L"Could not create the application window.", L"Nebula Open", MB_ICONERROR);
        return false;
    }

    std::wstring error;
    if (!renderer_.init(mainHwnd_, &error)) {
        MessageBoxW(mainHwnd_, error.c_str(), L"Nebula Open - Direct3D failed", MB_ICONERROR);
        return false;
    }
    initializeImGui();

    // Always create/refresh the portable settings file next to the executable
    // for normal runs. Screenshot mode intentionally leaves the file untouched.
    if (!screenshotMode_ && !saveSettings(settings_)) {
        showToast(utf8ToWide(tr("无法写入 settings.ini，请确认可执行文件所在目录可写",
                                "Could not write settings.ini; make sure the program folder is writable")));
    }

    sensorProbed_ = sensor_.probe(&sensorInitError_);
    if (sensorProbed_) hidPresent_ = sensor_.isHidPresent();

    timeBeginPeriod(1);
    timerPeriodSet_ = true;
    if (!screenshotMode_) {
        registerHotkeysFromArrays(settings_.hotkeyMods, settings_.hotkeyKeys, hotkeyErrors_);
    }
    refreshMonitors(true);
    applyOutputRefreshRate();
    ShowWindow(mainHwnd_, SW_SHOWDEFAULT);
    UpdateWindow(mainHwnd_);
    for (const auto& error : hotkeyErrors_) {
        if (!error.empty()) {
            showToast(utf8ToWide(tr("部分快捷键被占用，请在“快捷键”组中更改",
                                    "Some hotkeys are occupied; change them in the Hotkeys group")));
            break;
        }
    }
    if (screenshotMode_ && screenshotPreset_ >= 1) {
        enterFloatingMode();
        if (screenshotPreset_ >= 2) collapseFloatingToIcon();
    }
    lastFrameTime_ = std::chrono::steady_clock::now();
    firstFrame_ = true;
    return true;
}

void App::shutdown() {
    if (imGuiReady_) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        imGuiReady_ = false;
    }
    unregisterHotkeys();
    if (timerPeriodSet_) { timeEndPeriod(1); timerPeriodSet_ = false; }
    stopSession();
    if (!screenshotMode_) saveSettings(settings_);
    renderer_.shutdown();
    if (targetHwnd_) DestroyWindow(targetHwnd_);
    if (mainHwnd_) DestroyWindow(mainHwnd_);
    targetHwnd_ = nullptr;
    mainHwnd_ = nullptr;
    if (instance_) {
        UnregisterClassW(L"NebulaWindowsAppMain", instance_);
        UnregisterClassW(L"NebulaWindowsAppTarget", instance_);
    }
    g_app = nullptr;
}

LRESULT App::handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) {
            minimized_ = true;
        } else {
            minimized_ = false;
            pendingResizeW_ = (UINT)LOWORD(lParam);
            pendingResizeH_ = (UINT)HIWORD(lParam);
        }
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mmi = (MINMAXINFO*)lParam;
        if (floatingMode_) {
            if (floatingCollapsed_) {
                mmi->ptMinTrackSize.x = 1;
                mmi->ptMinTrackSize.y = 1;
            } else {
                mmi->ptMinTrackSize.x = (LONG)(320.0f * uiScale_);
                mmi->ptMinTrackSize.y = (LONG)(420.0f * uiScale_);
            }
        } else {
            mmi->ptMinTrackSize.x = (LONG)(1040.0f * uiScale_);
            mmi->ptMinTrackSize.y = (LONG)(680.0f * uiScale_);
        }
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_DISPLAYCHANGE:
        pendingDisplayChange_ = true;
        return 0;
    case WM_HOTKEY:
        if (wParam == 1) recenter();
        else if (wParam == 2) toggleSession();
        else if (wParam == 3) {
            if (driftCalibrating_) {
                cancelDriftCalibration(utf8ToWide(tr("漂移校准已取消", "Drift calibration cancelled")));
            } else {
                startDriftCalibration();
            }
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_KEYMENU) return 0;
        break;
    case WM_CLOSE:
        saveSettings(settings_);
        quit_ = true;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        quit_ = true;
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

const MonitorInfo* App::monitorByKey(const std::wstring& key) const {
    for (const auto& m : monitors_) if (m.key() == key) return &m;
    return nullptr;
}

int App::chooseTargetMonitor() const {
    if (settings_.targetKey == L"__preview__") return -1;
    if (!settings_.targetKey.empty()) {
        const MonitorInfo* m = monitorByKey(settings_.targetKey);
        if (m) return m->primary ? -1 : m->index;
    }
    for (const auto& m : monitors_) {
        if (!m.primary && m.isGlasses) return m.index;
    }
    return -1;
}

void App::applyTargetMonitor() {
    if (targetIndex_ < 0 || targetIndex_ >= (int)monitors_.size()) {
        renderer_.clearTarget();
        if (targetHwnd_) ShowWindow(targetHwnd_, SW_HIDE);
        targetShown_ = false;
        return;
    }
    const MonitorInfo& monitor = monitors_[(size_t)targetIndex_];
    std::wstring err;
    if (!renderer_.setTarget(targetHwnd_, &monitor, &err)) {
        errorBanner_ = err;
        ShowWindow(targetHwnd_, SW_HIDE);
        targetShown_ = false;
        return;
    }
    SetWindowPos(targetHwnd_, HWND_TOPMOST, monitor.desktopRect.left, monitor.desktopRect.top,
                 monitor.width, monitor.height, SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    errorBanner_.clear();
}

void App::applyOutputRefreshRate() {
    if (targetIndex_ < 0 || targetIndex_ >= (int)monitors_.size()) return;
    if (settings_.outputRefreshHz <= 0) return;
    const MonitorInfo& monitor = monitors_[(size_t)targetIndex_];
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsW(monitor.deviceName.c_str(), ENUM_CURRENT_SETTINGS, &dm)) {
        errorBanner_ = L"Could not read the current display mode.";
        settings_.outputRefreshHz = 0;
        return;
    }
    if ((int)dm.dmDisplayFrequency == settings_.outputRefreshHz) return;
    dm.dmDisplayFrequency = (DWORD)settings_.outputRefreshHz;
    dm.dmFields = DM_DISPLAYFREQUENCY;
    const LONG result = ChangeDisplaySettingsExW(monitor.deviceName.c_str(), &dm, nullptr, 0, nullptr);
    if (result != DISP_CHANGE_SUCCESSFUL) {
        errorBanner_ = L"This refresh rate is not supported by the current glasses mode.";
        settings_.outputRefreshHz = 0;
        saveSettings(settings_);
        return;
    }
    showToast(utf8ToWide(tr("刷新率已切换", "Refresh rate changed")));
    // Rebuild the target swap chain and re-enumerate monitor refresh rates.
    pendingDisplayChange_ = false;
    onDisplayChanged();
}

void App::refreshMonitors(bool initial) {
    const int oldTargetIndex = targetIndex_;
    const std::wstring oldTargetKey = (oldTargetIndex >= 0 && oldTargetIndex < (int)monitors_.size())
                                        ? monitors_[(size_t)oldTargetIndex].key()
                                        : std::wstring();
    std::wstring error;
    monitors_ = enumerateMonitors(&error);
    targetIndex_ = chooseTargetMonitor();
    const std::wstring newTargetKey = (targetIndex_ >= 0 && targetIndex_ < (int)monitors_.size())
                                        ? monitors_[(size_t)targetIndex_].key()
                                        : std::wstring();
    const bool targetChanged = oldTargetKey != newTargetKey;
    const bool targetMissing = targetIndex_ >= 0 && !renderer_.targetActive();
    if (targetChanged || targetMissing) {
        if (sessionRunning_) stopSession();
        applyTargetMonitor();
    }
    sourcesDirty_ = true;
    if (!initial) {
        showToast(utf8ToWide(tr("显示器布局已更新", "Display layout refreshed")));
    }
}

void App::updateSourceSelection() {
    const int count = settings_.aspectMode == 0 ? std::max(1, std::min(3, settings_.screenCount)) : 1;
    std::array<bool, 3> autoNeeded = {false, false, false};
    std::array<bool, 3> used = {false, false, false};
    std::array<int, 3> resolved = {-1, -1, -1};
    std::array<bool, 3> explicitBlack = {false, false, false};

    if (!forceTestPatterns_) {
        for (int i = 0; i < count; ++i) {
            const std::wstring& key = settings_.sourceKeys[(size_t)i];
            if (key == L"__pattern__") continue;
            if (key == L"__black__") {
                explicitBlack[(size_t)i] = true;
                continue;
            }
            if (!key.empty()) {
                const MonitorInfo* m = monitorByKey(key);
                if (m && m->index != targetIndex_) {
                    resolved[(size_t)i] = m->index;
                    used[(size_t)i] = true;
                    continue;
                }
            }
            autoNeeded[(size_t)i] = true;
        }

        // Auto uses virtual displays when any exist (the intended Nebula
        // workflow). Only when no virtual display is available do we fall back
        // to mirroring physical monitors, starting with the primary display.
        std::vector<int> candidates;
        bool anyVirtual = false;
        for (const auto& m : monitors_) {
            if (m.index != targetIndex_ && m.isVirtual) { anyVirtual = true; break; }
        }
        if (anyVirtual) {
            for (const auto& m : monitors_) {
                if (m.index != targetIndex_ && m.isVirtual) candidates.push_back(m.index);
            }
        } else {
            for (const auto& m : monitors_) if (m.index != targetIndex_ && m.primary) candidates.push_back(m.index);
            for (const auto& m : monitors_) if (m.index != targetIndex_ && !m.primary) candidates.push_back(m.index);
        }
        std::sort(candidates.begin(), candidates.end());

        for (int i = 0; i < count; ++i) {
            if (!autoNeeded[(size_t)i]) continue;
            for (int cursor : candidates) {
                bool already = false;
                for (int j = 0; j < 3; ++j) if (used[(size_t)j] && resolved[(size_t)j] == cursor) already = true;
                if (already) continue;
                resolved[(size_t)i] = cursor;
                used[(size_t)i] = true;
                break;
            }
        }
    }

    std::array<ScreenSourceSpec, 3> specs{};
    for (int i = 0; i < 3; ++i) {
        specs[(size_t)i].kind = ScreenSourceSpec::Kind::TestPattern;
        effectiveSourceMonitor_[(size_t)i] = -1;
        if (i < count && explicitBlack[(size_t)i]) {
            specs[(size_t)i].kind = ScreenSourceSpec::Kind::Black;
        } else if (i < count && resolved[(size_t)i] >= 0 && resolved[(size_t)i] < (int)monitors_.size()) {
            specs[(size_t)i].kind = ScreenSourceSpec::Kind::Monitor;
            specs[(size_t)i].monitor = monitors_[(size_t)resolved[(size_t)i]];
            effectiveSourceMonitor_[(size_t)i] = resolved[(size_t)i];
        }
    }
    renderer_.setSources(std::vector<ScreenSourceSpec>(specs.begin(), specs.end()));
    sourcesDirty_ = false;
}

bool App::isSensorActive() const {
    return sessionRunning_ && activeTrackerMode_ == TrackerMode::AirApi;
}

bool App::startSession() {
    if (sessionRunning_) return true;
    errorBanner_.clear();
    TrackerMode requested = (TrackerMode)settings_.trackerMode;
    if (forceTestPatterns_) requested = TrackerMode::Simulator;
    if (requested == TrackerMode::Auto) {
        if (sensorProbed_) hidPresent_ = sensor_.isHidPresent();
        requested = hidPresent_ ? TrackerMode::AirApi : TrackerMode::Simulator;
    }

    if (requested == TrackerMode::AirApi) {
        std::wstring err;
        const bool wasStarted = sensor_.isStarted();
        if (!sensor_.start(&err)) {
            if ((TrackerMode)settings_.trackerMode == TrackerMode::Auto) {
                requested = TrackerMode::Simulator;
                showToast(utf8ToWide(tr("未检测到眼镜传感器，已切换到模拟器",
                                         "No glasses sensor detected; using the simulator")));
            } else {
                errorBanner_ = err.empty() ? L"XREAL sensor could not be started." : err;
                return false;
            }
        } else {
            warmupSeconds_ = wasStarted ? 1.0f : 6.0f;
            hidPresent_ = true;
        }
    }

    activeTrackerMode_ = requested;
    sessionRunning_ = true;
    warmupActive_ = false;
    sensorValid_ = false;
    hasTrackingReference_ = false;
    integratedRelative_ = Quat::identity();
    driftCalibrating_ = false;
    driftCalibrationHasPrev_ = false;
    driftEstimator_.reset();
    simYawDeg_ = simPitchDeg_ = simRollDeg_ = 0.0f;
    smoothedCamera_ = Quat::identity();
    if (requested == TrackerMode::AirApi) {
        warmupActive_ = true;
        warmupStart_ = std::chrono::steady_clock::now();
    }

    if (renderer_.targetActive()) {
        if (const MonitorInfo* m = renderer_.targetMonitor()) {
            SetWindowPos(targetHwnd_, HWND_TOPMOST, m->desktopRect.left, m->desktopRect.top, m->width, m->height,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
            ShowWindow(targetHwnd_, SW_SHOWNOACTIVATE);
            targetShown_ = true;
        }
    }
    return true;
}

void App::stopSession() {
    if (!sessionRunning_) return;
    sessionRunning_ = false;
    warmupActive_ = false;
    hasTrackingReference_ = false;
    integratedRelative_ = Quat::identity();
    driftCalibrating_ = false;
    driftCalibrationHasPrev_ = false;
    driftEstimator_.reset();
    if (targetHwnd_) ShowWindow(targetHwnd_, SW_HIDE);
    targetShown_ = false;
    saveSettings(settings_);
}

void App::toggleSession() {
    if (sessionRunning_) stopSession();
    else startSession();
}

void App::resetTrackingReference(const Quat& raw, std::chrono::steady_clock::time_point now) {
    lastRawQuat_ = raw.normalized();
    lastRawTime_ = now;
    integratedRelative_ = Quat::identity();
    hasTrackingReference_ = true;
}

void App::startDriftCalibration() {
    if (!isSensorActive()) {
        showToast(utf8ToWide(tr("请先开始 XREAL 传感器投影", "Start projection with the XREAL sensor first")));
        return;
    }
    if (warmupActive_) {
        showToast(utf8ToWide(tr("传感器仍在校准，请稍候", "The sensor is still calibrating")));
        return;
    }
    if (!sensorValid_ || latestSensor_.quat.length() < 0.5f) {
        showToast(utf8ToWide(tr("等待有效的传感器数据", "Waiting for valid sensor data")));
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    driftCalibrating_ = true;
    driftCalibrationStart_ = now;
    driftCalibrationHasPrev_ = true;
    driftCalibrationPrevQuat_ = latestSensor_.quat;
    driftCalibrationPrevTime_ = now;
    driftEstimator_.reset();
    showToast(utf8ToWide(tr("开始漂移校准，请保持头部静止 3 秒",
                             "Starting drift calibration; keep your head still for 3 seconds")));
}

void App::cancelDriftCalibration(const std::wstring& toast) {
    if (!driftCalibrating_) return;
    driftCalibrating_ = false;
    driftCalibrationHasPrev_ = false;
    driftEstimator_.reset();
    if (!toast.empty()) showToast(toast);
}

bool App::processDriftCalibration(std::chrono::steady_clock::time_point now) {
    if (!driftCalibrating_) return false;
    if (!sensorValid_ || !isSensorActive() || warmupActive_) {
        cancelDriftCalibration(utf8ToWide(tr("传感器数据中断，漂移校准已取消",
                                            "Sensor data was interrupted; drift calibration cancelled")));
        return false;
    }

    if (driftCalibrationHasPrev_) {
        const float sampleDt = std::chrono::duration<float>(now - driftCalibrationPrevTime_).count();
        if (sampleDt > kDriftCalibrationMaxInterval) {
            cancelDriftCalibration(utf8ToWide(tr("采样不连续，漂移校准已取消",
                                                 "Sensor sampling was interrupted; drift calibration cancelled")));
            return false;
        }
        if (sampleDt > 1e-4f) {
            driftEstimator_.addSample(driftCalibrationPrevQuat_, latestSensor_.quat, sampleDt);
            driftCalibrationPrevQuat_ = latestSensor_.quat;
            driftCalibrationPrevTime_ = now;
            if (driftEstimator_.maxRateRadPerSec() > degToRad(kDriftCalibrationMaxRateDeg)) {
                cancelDriftCalibration(utf8ToWide(tr("检测到头部运动，请保持静止后重试",
                                                     "Head movement detected; keep still and try again")));
                return false;
            }
        }
    }

    const double elapsed = std::chrono::duration<double>(now - driftCalibrationStart_).count();
    if (elapsed < kDriftCalibrationSeconds) return false;

    if (driftEstimator_.elapsedSeconds() < kDriftCalibrationMinSeconds) {
        cancelDriftCalibration(utf8ToWide(tr("有效采样不足，漂移校准已取消，请重试",
                                             "Not enough stable samples; drift calibration cancelled, please retry")));
        return false;
    }

    const Vec3 bias = driftEstimator_.biasRadPerSec();
    if (bias.length() > degToRad(kDriftCalibrationMaxRateDeg)) {
        cancelDriftCalibration(utf8ToWide(tr("检测到过大漂移，漂移校准已取消，请检查传感器",
                                             "Excessive drift detected; calibration cancelled, check the sensor")));
        return false;
    }

    settings_.driftBiasX = bias.x;
    settings_.driftBiasY = bias.y;
    settings_.driftBiasZ = bias.z;
    settings_.driftCalibrationValid = true;
    settings_.driftCompensation = true;
    saveSettings(settings_);

    driftCalibrating_ = false;
    driftCalibrationHasPrev_ = false;
    driftEstimator_.reset();
    resetTrackingReference(latestSensor_.quat, now);
    smoothedCamera_ = Quat::identity();
    showToast(utf8ToWide(tr("漂移校准完成，视角已归中", "Drift calibrated; view recentered")));
    return true;
}

void App::unregisterHotkeys() {
    if (!mainHwnd_) return;
    for (int i = 0; i < kHotkeyActionCount; ++i) UnregisterHotKey(mainHwnd_, i + 1);
}

bool App::registerHotkeysFromArrays(const std::array<int, 3>& mods, const std::array<int, 3>& keys,
                                   std::array<std::wstring, 3>& errors) {
    unregisterHotkeys();
    errors.fill(L"");
    bool allOk = true;

    for (int i = 0; i < kHotkeyActionCount; ++i) {
        const int key = keys[(size_t)i];
        if (key == 0) continue;
        const int modifierBits = mods[(size_t)i] & 15;
        if (!validHotkeyCombination(modifierBits, key)) {
            errors[(size_t)i] = utf8ToWide(tr("需要至少一个修饰键（Ctrl/Alt/Shift/Win），或使用 F1-F24 键",
                                              "Use at least one modifier (Ctrl/Alt/Shift/Win), or an F1-F24 key"));
            allOk = false;
            continue;
        }

        bool duplicate = false;
        for (int j = 0; j < i; ++j) {
            if (keys[(size_t)j] != 0 && keys[(size_t)j] == key && (mods[(size_t)j] & 15) == modifierBits) {
                errors[(size_t)i] = utf8ToWide(std::string(tr("与“", "Duplicate of ")) + hotkeyActionLabel(j) +
                                               tr("”重复", ""));
                duplicate = true;
                allOk = false;
                break;
            }
        }
        if (duplicate) continue;

        if (!RegisterHotKey(mainHwnd_, i + 1, (UINT)modifierBits | MOD_NOREPEAT, (UINT)key)) {
            errors[(size_t)i] = describeHotkeyRegistrationError(GetLastError());
            allOk = false;
        }
    }
    return allOk;
}

void App::retryHotkeys() {
    std::array<std::wstring, 3> errors;
    const bool ok = registerHotkeysFromArrays(settings_.hotkeyMods, settings_.hotkeyKeys, errors);
    hotkeyErrors_ = errors;
    showToast(utf8ToWide(tr(ok ? "快捷键已重新注册" : "仍有快捷键无法注册",
                            ok ? "Hotkeys registered" : "Some hotkeys are still unavailable")));
}

void App::beginHotkeyCapture(int action) {
    if (action < 0 || action >= kHotkeyActionCount || hotkeyCaptureAction_ >= 0) return;
    unregisterHotkeys();
    hotkeyCaptureAction_ = action;
    hotkeyCaptureMessage_.clear();
    settings_.groupOpen[1] = true;
    SetForegroundWindow(mainHwnd_);
    SetFocus(mainHwnd_);
    showToast(utf8ToWide(std::string(tr("请按下新的快捷键：", "Press the new hotkey: ")) + hotkeyActionLabel(action)));
}

void App::finishHotkeyCapture(int mods, int vk) {
    if (hotkeyCaptureAction_ < 0) return;
    const int action = hotkeyCaptureAction_;
    if (!validHotkeyCombination(mods, vk)) {
        hotkeyCaptureMessage_ = utf8ToWide(tr("需要至少一个修饰键（Ctrl/Alt/Shift/Win），或使用 F1-F24 键",
                                              "Use at least one modifier (Ctrl/Alt/Shift/Win), or an F1-F24 key"));
        return;
    }

    std::array<int, 3> newMods = settings_.hotkeyMods;
    std::array<int, 3> newKeys = settings_.hotkeyKeys;
    newMods[(size_t)action] = mods;
    newKeys[(size_t)action] = vk;

    for (int j = 0; j < kHotkeyActionCount; ++j) {
        if (j == action) continue;
        if (newKeys[(size_t)j] != 0 && newKeys[(size_t)j] == vk && (newMods[(size_t)j] & 15) == mods) {
            hotkeyCaptureMessage_ = utf8ToWide(std::string(tr("该组合已分配给“", "Already assigned to ")) +
                                               hotkeyActionLabel(j) + tr("”", ""));
            return;
        }
    }

    std::array<std::wstring, 3> errors;
    registerHotkeysFromArrays(newMods, newKeys, errors);
    if (!errors[(size_t)action].empty()) {
        unregisterHotkeys();
        hotkeyCaptureMessage_ = utf8ToWide(std::string(tr("无法使用该组合：", "Cannot use this combination: ")) +
                                           wideToUtf8(errors[(size_t)action]));
        return;
    }

    settings_.hotkeyMods = newMods;
    settings_.hotkeyKeys = newKeys;
    hotkeyErrors_ = errors;
    hotkeyCaptureAction_ = -1;
    hotkeyCaptureMessage_.clear();
    saveSettings(settings_);

    bool otherErrors = false;
    for (const auto& error : errors) if (!error.empty()) otherErrors = true;
    showToast(utf8ToWide(tr(otherErrors ? "快捷键已更新，但仍有关联冲突" : "快捷键已更新",
                            otherErrors ? "Hotkey updated, but some conflicts remain" : "Hotkey updated")));
}

void App::cancelHotkeyCapture() {
    if (hotkeyCaptureAction_ < 0) return;
    hotkeyCaptureAction_ = -1;
    hotkeyCaptureMessage_.clear();
    std::array<std::wstring, 3> errors;
    registerHotkeysFromArrays(settings_.hotkeyMods, settings_.hotkeyKeys, errors);
    hotkeyErrors_ = errors;
    showToast(utf8ToWide(tr("已取消快捷键更改", "Hotkey change cancelled")));
}

void App::clearHotkey(int action) {
    if (action < 0 || action >= kHotkeyActionCount || hotkeyCaptureAction_ >= 0) return;
    std::array<int, 3> newKeys = settings_.hotkeyKeys;
    newKeys[(size_t)action] = 0;
    std::array<std::wstring, 3> errors;
    registerHotkeysFromArrays(settings_.hotkeyMods, newKeys, errors);
    settings_.hotkeyKeys = newKeys;
    hotkeyErrors_ = errors;
    saveSettings(settings_);
    bool othersFailed = false;
    for (const auto& error : errors) if (!error.empty()) othersFailed = true;
    showToast(utf8ToWide(tr(othersFailed ? "快捷键已清除，但仍有关联冲突" : "快捷键已清除",
                            othersFailed ? "Hotkey cleared, but some conflicts remain" : "Hotkey cleared")));
}

void App::enterFloatingMode() {
    if (!mainHwnd_ || floatingMode_ || hotkeyCaptureAction_ >= 0) return;

    normalPlacement_.length = sizeof(WINDOWPLACEMENT);
    GetWindowPlacement(mainHwnd_, &normalPlacement_);
    normalStyle_ = GetWindowLongPtrW(mainHwnd_, GWL_STYLE);
    normalExStyle_ = GetWindowLongPtrW(mainHwnd_, GWL_EXSTYLE);

    if (IsIconic(mainHwnd_) || IsZoomed(mainHwnd_)) ShowWindow(mainHwnd_, SW_RESTORE);

    RECT r{};
    if (hasFloatingRect_ && floatingRectUsable(floatingRect_)) r = floatingRect_;
    else r = defaultFloatingWindowRect(uiScale_);
    floatingRect_ = r;
    hasFloatingRect_ = true;

    SetWindowRgn(mainHwnd_, nullptr, TRUE);
    SetWindowLongPtrW(mainHwnd_, GWL_STYLE, normalStyle_);
    SetWindowLongPtrW(mainHwnd_, GWL_EXSTYLE, normalExStyle_);
    SetWindowTextW(mainHwnd_, L"Nebula Open 悬浮窗");

    floatingMode_ = true;
    floatingCollapsed_ = false;
    iconMouseDown_ = false;
    iconDragged_ = false;

    SetWindowPos(mainHwnd_, settings_.floatingTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetForegroundWindow(mainHwnd_);
}

void App::applyFloatingTopmost() {
    if (!mainHwnd_ || !floatingMode_) return;
    SetWindowPos(mainHwnd_, settings_.floatingTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void App::leaveFloatingMode() {
    if (!mainHwnd_ || !floatingMode_) return;
    if (hotkeyCaptureAction_ >= 0) cancelHotkeyCapture();

    if (!floatingCollapsed_) {
        if (IsZoomed(mainHwnd_)) ShowWindow(mainHwnd_, SW_RESTORE);
        RECT r{};
        if (GetWindowRect(mainHwnd_, &r) && r.right > r.left && r.bottom > r.top) {
            floatingRect_ = r;
            hasFloatingRect_ = true;
        }
    } else if (iconMouseDown_) {
        iconMouseDown_ = false;
        iconDragged_ = false;
        ReleaseCapture();
    }

    floatingMode_ = false;
    floatingCollapsed_ = false;
    iconMouseDown_ = false;
    iconDragged_ = false;

    SetWindowRgn(mainHwnd_, nullptr, TRUE);
    SetWindowLongPtrW(mainHwnd_, GWL_STYLE, normalStyle_);
    SetWindowLongPtrW(mainHwnd_, GWL_EXSTYLE, normalExStyle_);
    normalPlacement_.length = sizeof(WINDOWPLACEMENT);
    SetWindowPlacement(mainHwnd_, &normalPlacement_);
    SetWindowPos(mainHwnd_, HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    SetWindowTextW(mainHwnd_, L"Nebula Open for Windows");
    SetForegroundWindow(mainHwnd_);
}

void App::collapseFloatingToIcon() {
    if (!mainHwnd_ || !floatingMode_ || floatingCollapsed_ || hotkeyCaptureAction_ >= 0) return;
    if (IsZoomed(mainHwnd_)) ShowWindow(mainHwnd_, SW_RESTORE);

    RECT r{};
    if (GetWindowRect(mainHwnd_, &r)) {
        floatingRect_ = r;
        hasFloatingRect_ = true;
    }

    const int iconSize = std::max(40, (int)std::lround(64.0f * uiScale_));
    RECT icon{};
    if (hasFloatingIconRect_ && MonitorFromRect(&floatingIconRect_, MONITOR_DEFAULTTONULL) != nullptr) {
        icon.left = floatingIconRect_.left;
        icon.top = floatingIconRect_.top;
    } else {
        icon.left = floatingRect_.right - iconSize;
        icon.top = floatingRect_.top;
    }
    icon.right = icon.left + iconSize;
    icon.bottom = icon.top + iconSize;
    floatingIconRect_ = icon;
    hasFloatingIconRect_ = true;

    floatingCollapsed_ = true;
    iconMouseDown_ = false;
    iconDragged_ = false;

    const LONG_PTR iconStyle = (GetWindowLongPtrW(mainHwnd_, GWL_STYLE) & ~(LONG_PTR)WS_OVERLAPPEDWINDOW) |
                               (LONG_PTR)WS_POPUP;
    SetWindowLongPtrW(mainHwnd_, GWL_STYLE, iconStyle);
    SetWindowPos(mainHwnd_, settings_.floatingTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 icon.left, icon.top, iconSize, iconSize, SWP_FRAMECHANGED | SWP_NOACTIVATE);
    HRGN region = CreateEllipticRgn(0, 0, iconSize, iconSize);
    if (region) {
        if (!SetWindowRgn(mainHwnd_, region, TRUE)) DeleteObject(region);
    }
    SetWindowTextW(mainHwnd_, L"Nebula Open");
}

void App::expandFloatingFromIcon() {
    if (!mainHwnd_ || !floatingMode_ || !floatingCollapsed_) return;
    if (iconMouseDown_) {
        iconMouseDown_ = false;
        iconDragged_ = false;
        ReleaseCapture();
    }

    RECT r{};
    if (hasFloatingRect_ && floatingRectUsable(floatingRect_)) r = floatingRect_;
    else r = defaultFloatingWindowRect(uiScale_);
    floatingRect_ = r;
    hasFloatingRect_ = true;

    floatingCollapsed_ = false;
    SetWindowRgn(mainHwnd_, nullptr, TRUE);
    SetWindowLongPtrW(mainHwnd_, GWL_STYLE, normalStyle_);
    SetWindowLongPtrW(mainHwnd_, GWL_EXSTYLE, normalExStyle_);
    SetWindowTextW(mainHwnd_, L"Nebula Open 悬浮窗");
    SetWindowPos(mainHwnd_, settings_.floatingTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_FRAMECHANGED | SWP_NOACTIVATE);
    SetForegroundWindow(mainHwnd_);
    SetFocus(mainHwnd_);
}

bool App::handleFloatingIconInput(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    (void)wParam;
    if (!floatingMode_ || !floatingCollapsed_) return false;

    switch (msg) {
    case WM_LBUTTONDOWN:
        if (hotkeyCaptureAction_ >= 0) return false;
        iconMouseDown_ = true;
        iconDragged_ = false;
        GetCursorPos(&iconDragStartCursor_);
        GetWindowRect(mainHwnd_, &iconDragStartWindow_);
        SetCapture(mainHwnd_);
        return true;
    case WM_MOUSEMOVE:
        if (iconMouseDown_) {
            POINT pt{};
            GetCursorPos(&pt);
            const int dx = pt.x - iconDragStartCursor_.x;
            const int dy = pt.y - iconDragStartCursor_.y;
            const int threshold = std::max(3, GetSystemMetrics(SM_CXDRAG));
            if (!iconDragged_ && (std::abs(dx) > threshold || std::abs(dy) > threshold)) iconDragged_ = true;
            if (iconDragged_) {
                SetWindowPos(mainHwnd_, nullptr, iconDragStartWindow_.left + dx, iconDragStartWindow_.top + dy,
                             0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return true;
        }
        break;
    case WM_LBUTTONUP:
        if (iconMouseDown_) {
            const bool wasDragged = iconDragged_;
            iconMouseDown_ = false;
            iconDragged_ = false;
            ReleaseCapture();
            GetWindowRect(mainHwnd_, &floatingIconRect_);
            hasFloatingIconRect_ = true;
            if (!wasDragged) expandFloatingFromIcon();
            return true;
        }
        break;
    case WM_CAPTURECHANGED:
        if (iconMouseDown_ && (HWND)lParam != mainHwnd_) {
            iconMouseDown_ = false;
            iconDragged_ = false;
        }
        return true;
    default:
        break;
    }
    return false;
}

bool App::preHandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (handleFloatingIconInput(hwnd, msg, wParam, lParam)) return true;
    if (hotkeyCaptureAction_ < 0) return false;

    if (msg == WM_KILLFOCUS) {
        cancelHotkeyCapture();
        return false;
    }
    if (msg == WM_SYSCHAR || msg == WM_CHAR) return true;
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return false;

    if ((lParam & (1LL << 30)) != 0) return true; // ignore auto-repeat
    const UINT vk = (UINT)wParam;
    if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN ||
        vk == VK_CAPITAL) {
        return true;
    }
    if (vk == VK_ESCAPE) {
        cancelHotkeyCapture();
        return true;
    }
    if (!isSupportedHotkeyKey((int)vk)) {
        hotkeyCaptureMessage_ = utf8ToWide(tr("不支持的按键，请使用字母、数字、F1-F24 或方向键",
                                              "Unsupported key; use letters, digits, F1-F24 or arrow keys"));
        return true;
    }

    UINT mods = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) mods |= kHotkeyModCtrl;
    if (GetKeyState(VK_MENU) & 0x8000) mods |= kHotkeyModAlt;
    if (GetKeyState(VK_SHIFT) & 0x8000) mods |= kHotkeyModShift;
    if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) mods |= kHotkeyModWin;
    if (mods == 0 && !isFunctionKey((int)vk)) {
        hotkeyCaptureMessage_ = utf8ToWide(tr("请至少使用一个修饰键（Ctrl/Alt/Shift/Win），或使用 F1-F24 键",
                                              "Use at least one modifier (Ctrl/Alt/Shift/Win), or an F1-F24 key"));
        return true;
    }

    finishHotkeyCapture((int)mods, (int)vk);
    return true;
}

void App::recenter() {
    if (isSensorActive()) {
        if (warmupActive_) {
            showToast(utf8ToWide(tr("传感器仍在校准，请稍候", "The sensor is still calibrating")));
            return;
        }
        if (driftCalibrating_) {
            showToast(utf8ToWide(tr("正在校准漂移，请保持头部静止", "Drift calibration is running; keep your head still")));
            return;
        }
        const SensorFrame f = sensor_.read();
        if (!f.valid) {
            showToast(utf8ToWide(tr("等待有效的传感器数据", "Waiting for valid sensor data")));
            return;
        }
        latestSensor_ = f;
        resetTrackingReference(f.quat, std::chrono::steady_clock::now());
        smoothedCamera_ = Quat::identity();
        showToast(utf8ToWide(tr("视角已归中", "View recentered")));
    } else {
        simYawDeg_ = simPitchDeg_ = simRollDeg_ = 0.0f;
        smoothedCamera_ = Quat::identity();
        showToast(utf8ToWide(tr("视角已归中", "View recentered")));
    }
}

void App::updateTracking(float dt) {
    if (dt <= 0.0f) dt = 1.0f / 60.0f;
    if (dt > 0.1f) dt = 0.1f;
    Quat target = Quat::identity();
    const bool sensorActive = isSensorActive();
    const auto now = std::chrono::steady_clock::now();

    if (sensorActive) {
        latestSensor_ = sensor_.read();
        sensorValid_ = latestSensor_.valid;

        if (warmupActive_) {
            const double elapsed = std::chrono::duration<double>(now - warmupStart_).count();
            if (elapsed >= warmupSeconds_ && sensorValid_) {
                warmupActive_ = false;
                resetTrackingReference(latestSensor_.quat, now);
                smoothedCamera_ = Quat::identity();
                showToast(utf8ToWide(tr("传感器已就绪，视角已归中", "Sensor ready; view recentered")));
            }
            target = Quat::identity();
        } else if (sensorValid_) {
            if (!hasTrackingReference_) {
                resetTrackingReference(latestSensor_.quat, now);
                target = Quat::identity();
            } else {
                float sampleDt = std::chrono::duration<float>(now - lastRawTime_).count();
                if (sampleDt < 0.0f) sampleDt = 0.0f;
                if (sampleDt > 0.5f) {
                    // Switching to another window can throttle our frame loop for
                    // a moment. That must not recenter the view or hide the user's
                    // current head pose. Rebase the raw reference while keeping the
                    // current integrated orientation, so the view stays put and
                    // tracking resumes from this pose.
                    lastRawQuat_ = latestSensor_.quat;
                    lastRawTime_ = now;
                    target = cameraQuatWithGains(airSensorCameraQuat(integratedRelative_),
                                                 settings_.yawSensitivity, settings_.pitchSensitivity,
                                                 settings_.rollSensitivity);
                } else {
                    Quat delta = (lastRawQuat_.conjugate() * latestSensor_.quat).normalized();
                    if (settings_.driftCalibrationValid && settings_.driftCompensation) {
                        const Vec3 bias{settings_.driftBiasX, settings_.driftBiasY, settings_.driftBiasZ};
                        delta = removeBodyDrift(delta, bias, sampleDt);
                    }
                    integratedRelative_ = (integratedRelative_ * delta).normalized();
                    lastRawQuat_ = latestSensor_.quat;
                    lastRawTime_ = now;
                    target = cameraQuatWithGains(airSensorCameraQuat(integratedRelative_),
                                                 settings_.yawSensitivity, settings_.pitchSensitivity,
                                                 settings_.rollSensitivity);
                }
            }
        } else {
            target = smoothedCamera_;
        }

        if (driftCalibrating_) {
            if (processDriftCalibration(now)) target = Quat::identity();
        }

        const float stabilizationTau = kMaxStabilizationExtraTau * clampf(settings_.stabilization, 0.0f, 1.0f);
        smoothedCamera_ = smoothOrientation(smoothedCamera_, target, dt,
                                            kSensorSmoothingTau + stabilizationTau);
    } else {
        target = cameraQuatWithGains(simulatorCameraQuat(simYawDeg_, simPitchDeg_, simRollDeg_),
                                     settings_.yawSensitivity, settings_.pitchSensitivity,
                                     settings_.rollSensitivity);
        const float stabilizationTau = kMaxStabilizationExtraTau * clampf(settings_.stabilization, 0.0f, 1.0f);
        smoothedCamera_ = smoothOrientation(smoothedCamera_, target, dt,
                                            kSimulatorSmoothingTau + stabilizationTau);
    }
}

App::Layout App::computeLayout(float width, float height) const {
    Layout l;
    const float s = uiScale_;
    l.width = width;
    l.height = height;
    l.scale = s;
    l.headerH = 64.0f * s;
    l.margin = 22.0f * s;
    l.sidebarX = l.margin;
    l.sidebarY = l.headerH + l.margin;
    l.sidebarW = std::min(354.0f * s, std::max(220.0f * s, width * 0.35f));
    l.sidebarH = std::max(100.0f * s, height - l.sidebarY - l.margin);
    l.panelX = l.sidebarX + l.sidebarW + 18.0f * s;
    l.panelY = l.sidebarY;
    l.panelW = std::max(100.0f * s, width - l.panelX - l.margin);
    l.panelH = l.sidebarH;
    const float pad = 18.0f * s;
    const float titleH = 28.0f * s;
    const float areaX = l.panelX + pad;
    const float areaY = l.panelY + pad + titleH;
    const float areaW = std::max(16.0f, l.panelW - 2.0f * pad);
    const float areaH = std::max(16.0f, l.panelH - 2.0f * pad - titleH);
    float imageW = areaW;
    float imageH = imageW * 9.0f / 16.0f;
    if (imageH > areaH) {
        imageH = areaH;
        imageW = imageH * 16.0f / 9.0f;
    }
    l.imageW = imageW;
    l.imageH = imageH;
    l.imageX = areaX + (areaW - imageW) * 0.5f;
    l.imageY = areaY + (areaH - imageH) * 0.5f;
    int texW = (int)std::lround(std::min(imageW, 1600.0f));
    texW = std::max(320, std::min(1920, texW));
    if (texW % 2) ++texW;
    l.previewTexW = texW;
    l.previewTexH = std::max(180, (int)std::lround(texW * 9.0 / 16.0));
    return l;
}

void App::showToast(const std::wstring& text) {
    toastText_ = text;
    toastUntil_ = std::chrono::steady_clock::now() + std::chrono::seconds(3);
}

void App::onDisplayChanged() {
    if (sessionRunning_) stopSession();
    // A mode/resolution change invalidates the target swap chain even when the
    // same glasses monitor is still attached.
    renderer_.clearTarget();
    refreshMonitors(false);
}

void App::drawHeader(Layout& layout, ImDrawList* dl) {
    ImVec2 wp = ImGui::GetWindowPos();
    const float s = layout.scale;
    const float w = layout.width;
    dl->AddRectFilled(wp, ImVec2(wp.x + w, wp.y + layout.headerH), IM_COL32(9, 14, 24, 255));
    dl->AddLine(ImVec2(wp.x, wp.y + layout.headerH - 0.5f), ImVec2(wp.x + w, wp.y + layout.headerH - 0.5f),
                IM_COL32(30, 46, 72, 255), 1.0f);
    dl->AddRectFilledMultiColor(ImVec2(wp.x, wp.y), ImVec2(wp.x + w, wp.y + layout.headerH),
                                IM_COL32(19, 31, 50, 90), IM_COL32(10, 24, 38, 30),
                                IM_COL32(7, 15, 25, 0), IM_COL32(8, 17, 29, 20));

    const ImVec2 logoCenter(wp.x + 34.0f * s, wp.y + layout.headerH * 0.5f);
    const float r = 14.0f * s;
    dl->AddCircle(logoCenter, r, kColAccent, 40, 2.4f * s);
    dl->AddCircleFilled(ImVec2(logoCenter.x + 0.5f * s, logoCenter.y - 0.5f * s), 4.6f * s, kColText);
    dl->AddLine(ImVec2(logoCenter.x - r * 0.72f, logoCenter.y + r * 0.46f),
                ImVec2(logoCenter.x + r * 0.72f, logoCenter.y - r * 0.48f), kColAccent, 2.0f * s);
    dl->AddCircleFilled(ImVec2(logoCenter.x + r * 0.80f, logoCenter.y - r * 0.54f), 2.4f * s, kColAccent);

    ImFont* font = ImGui::GetFont();
    dl->AddText(font, 25.0f * s, ImVec2(wp.x + 62.0f * s, wp.y + 7.0f * s), kColText, "Nebula Open");
    dl->AddText(font, 11.0f * s, ImVec2(wp.x + 62.0f * s, wp.y + 36.0f * s), kColMuted,
                tr("for Windows · 开源 3DoF 多虚拟屏幕工作台", "for Windows · open-source 3DoF multi-screen workspace"));

    // Right-hand status chips.
    std::string sensorChip;
    ImU32 sensorDot = kColMuted;
    if (sessionRunning_) {
        if (activeTrackerMode_ == TrackerMode::AirApi) {
            if (warmupActive_) {
                sensorChip = tr("校准中", "Calibrating");
                sensorDot = kColWarn;
            } else if (hasTrackingReference_) {
                sensorChip = tr("XREAL 实时", "XREAL live");
                sensorDot = kColGood;
            } else {
                sensorChip = tr("等待数据", "Waiting for data");
                sensorDot = kColWarn;
            }
        } else {
            sensorChip = tr("模拟器", "Simulator");
            sensorDot = kColAccent;
        }
    } else if (hidPresent_) {
        sensorChip = tr("XREAL 就绪", "XREAL ready");
        sensorDot = kColAccent;
    } else {
        sensorChip = tr("未连接眼镜", "No glasses");
        sensorDot = kColFaint;
    }

    std::string targetChip;
    ImU32 targetDot = kColFaint;
    if (targetIndex_ >= 0 && targetIndex_ < (int)monitors_.size()) {
        targetChip = wideToUtf8(monitors_[(size_t)targetIndex_].friendlyName);
        targetDot = kColGood;
    } else {
        targetChip = tr("仅预览", "Preview only");
    }

    const float chipH = 25.0f * s;
    const float chipGap = 8.0f * s;
    const float chipPad = 10.0f * s;
    const float dotRadius = 3.0f * s;
    const float chipFont = 11.5f * s;
    float xRight = wp.x + w - layout.margin;
    auto addChip = [&](const std::string& text, ImU32 dot) {
        const ImVec2 ts = font->CalcTextSizeA(chipFont, FLT_MAX, 0.0f, text.c_str());
        const float cw = chipPad * 2.0f + dotRadius * 2.0f + 7.0f * s + ts.x;
        const float x0 = xRight - cw;
        if (x0 < wp.x + 360.0f * s) return;
        const ImVec2 p0(x0, wp.y + (layout.headerH - chipH) * 0.5f);
        const ImVec2 p1(x0 + cw, p0.y + chipH);
        dl->AddRectFilled(p0, p1, IM_COL32(15, 25, 41, 225), chipH * 0.5f);
        dl->AddRect(p0, p1, IM_COL32(38, 57, 87, 255), chipH * 0.5f, 0, 1.0f * s);
        dl->AddCircleFilled(ImVec2(p0.x + chipPad + dotRadius, p0.y + chipH * 0.5f), dotRadius, dot);
        dl->AddText(font, chipFont, ImVec2(p0.x + chipPad + dotRadius * 2.0f + 7.0f * s,
                                          p0.y + (chipH - ts.y) * 0.5f), kColText, text.c_str());
        xRight = x0 - chipGap;
    };
    auto addActionChip = [&](const std::string& text, ImU32 dot) {
        const ImVec2 ts = font->CalcTextSizeA(chipFont, FLT_MAX, 0.0f, text.c_str());
        const float cw = chipPad * 2.0f + dotRadius * 2.0f + 7.0f * s + ts.x;
        const float x0 = xRight - cw;
        if (x0 < wp.x + 360.0f * s) return;
        const ImVec2 p0(x0, wp.y + (layout.headerH - chipH) * 0.5f);
        const ImVec2 p1(x0 + cw, p0.y + chipH);
        const bool hovered = hotkeyCaptureAction_ < 0 && ImGui::IsMouseHoveringRect(p0, p1);
        dl->AddRectFilled(p0, p1, hovered ? IM_COL32(25, 42, 66, 240) : IM_COL32(15, 25, 41, 225), chipH * 0.5f);
        dl->AddRect(p0, p1, hovered ? IM_COL32(68, 118, 163, 255) : IM_COL32(38, 57, 87, 255),
                    chipH * 0.5f, 0, 1.0f * s);
        dl->AddCircleFilled(ImVec2(p0.x + chipPad + dotRadius, p0.y + chipH * 0.5f), dotRadius, dot);
        dl->AddText(font, chipFont, ImVec2(p0.x + chipPad + dotRadius * 2.0f + 7.0f * s,
                                          p0.y + (chipH - ts.y) * 0.5f), kColText, text.c_str());
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) enterFloatingMode();
        xRight = x0 - chipGap;
    };
    addActionChip(tr("悬浮窗", "Float"), kColAccent);
    bool hotkeyConflict = false;
    for (const auto& error : hotkeyErrors_) {
        if (!error.empty()) hotkeyConflict = true;
    }
    if (hotkeyConflict) addChip(tr("快捷键冲突", "Hotkey conflict"), kColDanger);
    char fpsBuf[32]{};
    snprintf(fpsBuf, sizeof(fpsBuf), "%.0f FPS", fps_);
    addChip(fpsBuf, kColFaint);
    addChip(sensorChip, sensorDot);
    addChip(targetChip, targetDot);
}

void App::drawSidebar(Layout& layout) {
    const float s = layout.scale;
    ImGui::SetCursorScreenPos(ImVec2(layout.sidebarX, layout.sidebarY));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f * s, 15.0f * s));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 13.0f * s);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f * s);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(12, 20, 33, 242));
    ImGui::PushStyleColor(ImGuiCol_Border, kColPanelBorder);

    const ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysUseWindowPadding;
    if (ImGui::BeginChild("##Sidebar", ImVec2(layout.sidebarW, layout.sidebarH), ImGuiChildFlags_Borders, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* font = ImGui::GetFont();
        const float contentW = ImGui::GetContentRegionAvail().x;

        auto section = [&](const char* title, const char* id, size_t index) -> bool {
            ImGui::Spacing();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float headerH = 18.0f * s;
            ImGui::InvisibleButton(id, ImVec2(contentW, headerH));
            const bool hovered = ImGui::IsItemHovered();
            const bool lockedOpen = (index == 1 && hotkeyCaptureAction_ >= 0);
            if (ImGui::IsItemClicked() && !lockedOpen) {
                settings_.groupOpen[index] = !settings_.groupOpen[index];
                saveSettings(settings_);
            }
            const bool open = settings_.groupOpen[index] || lockedOpen;
            if (hovered) {
                dl->AddRectFilled(p, ImVec2(p.x + contentW, p.y + headerH), IM_COL32(255, 255, 255, 12), 4.0f * s);
            }
            dl->AddRectFilled(ImVec2(p.x, p.y + 2.0f * s), ImVec2(p.x + 3.0f * s, p.y + 15.0f * s), kColAccent);
            dl->AddText(font, 12.0f * s, ImVec2(p.x + 10.0f * s, p.y), kColAccent, title);
            const float cx = p.x + contentW - 9.0f * s;
            const float cy = p.y + 9.0f * s;
            if (open) {
                dl->AddLine(ImVec2(cx - 3.0f * s, cy - 2.0f * s), ImVec2(cx, cy + 1.0f * s), kColMuted, 1.5f * s);
                dl->AddLine(ImVec2(cx, cy + 1.0f * s), ImVec2(cx + 3.0f * s, cy - 2.0f * s), kColMuted, 1.5f * s);
            } else {
                dl->AddLine(ImVec2(cx - 2.0f * s, cy - 3.0f * s), ImVec2(cx + 1.0f * s, cy), kColMuted, 1.5f * s);
                dl->AddLine(ImVec2(cx + 1.0f * s, cy), ImVec2(cx - 2.0f * s, cy + 3.0f * s), kColMuted, 1.5f * s);
            }
            if (open) ImGui::Dummy(ImVec2(0.0f, 3.0f * s));
            return open;
        };
        auto smallLabel = [&](const char* text) {
            ImGui::TextColored(color4(kColMuted), "%s", text);
        };
        auto tinyText = [&](const std::string& text, ImU32 col) {
            ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddText(font, 11.0f * s, p, col, text.c_str());
            ImGui::Dummy(ImVec2(0.0f, 14.0f * s));
        };
        auto sliderRow = [&](const char* label, const char* id, float* value, float minV, float maxV,
                             const char* format, const char* tooltip) {
            const float avail = ImGui::GetContentRegionAvail().x;
            ImGui::TextUnformatted(label);
            char valueBuf[64]{};
            snprintf(valueBuf, sizeof(valueBuf), format, *value);
            ImGui::SameLine(std::max(0.0f, avail - ImGui::CalcTextSize(valueBuf).x));
            ImGui::TextColored(color4(kColAccent), "%s", valueBuf);
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::SliderFloat(id, value, minV, maxV, "", ImGuiSliderFlags_AlwaysClamp);
            const bool released = ImGui::IsItemDeactivatedAfterEdit();
            if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                ImGui::SetTooltip("%s", tooltip);
            }
            return released;
        };

        if (section(tr("会话 / SESSION", "SESSION"), "##secSession", 0)) {

        smallLabel(tr("追踪方式", "Tracker"));
        {
            const char* items[] = {
                tr("自动（检测眼镜）", "Automatic (detect glasses)"),
                tr("XREAL 眼镜传感器", "XREAL glasses sensor"),
                tr("模拟器", "Simulator"),
            };
            int mode = std::max(0, std::min(2, settings_.trackerMode));
            ImGui::BeginDisabled(sessionRunning_);
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::Combo("##trackerMode", &mode, items, 3)) {
                settings_.trackerMode = mode;
                saveSettings(settings_);
            }
            ImGui::EndDisabled();
        }

        const float refreshRowRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        smallLabel(tr("眼镜输出", "Glasses output"));
        {
            const MonitorInfo* target = (targetIndex_ >= 0 && targetIndex_ < (int)monitors_.size())
                                            ? &monitors_[(size_t)targetIndex_] : nullptr;
            std::vector<int> rates = target ? target->refreshRates : std::vector<int>{};
            const int currentRate = target ? target->refreshHz : 0;
            if (rates.empty() && currentRate > 0) rates.push_back(currentRate);
            std::vector<std::string> rateLabels;
            for (int rate : rates) rateLabels.push_back(std::string(tr("刷新 ", "Refresh ")) + std::to_string(rate) + " Hz");
            if (rateLabels.empty()) rateLabels.push_back("--");
            std::vector<const char*> ratePtrs;
            for (auto& l : rateLabels) ratePtrs.push_back(l.c_str());
            int selectedRate = 0;
            for (int i = 0; i < (int)rates.size(); ++i) if (rates[(size_t)i] == currentRate) selectedRate = i;
            const float comboW = 122.0f * s;
            ImGui::SameLine();
            ImGui::SetCursorPosX(refreshRowRight - comboW);
            ImGui::SetNextItemWidth(comboW);
            ImGui::BeginDisabled(sessionRunning_ || !target || rates.size() <= 1);
            if (ImGui::Combo("##refreshRate", &selectedRate, ratePtrs.data(), (int)ratePtrs.size()) && target) {
                const int chosen = rates[(size_t)selectedRate];
                settings_.outputRefreshHz = (chosen == target->refreshHz) ? 0 : chosen;
                saveSettings(settings_);
                if (chosen != target->refreshHz) applyOutputRefreshRate();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayNormal)) {
                ImGui::SetTooltip("%s", tr("眼镜输出刷新率（停止投影后可修改）", "Glasses output refresh rate (editable while stopped)"));
            }
            ImGui::EndDisabled();
        }
        {
            std::vector<std::string> labels;
            std::vector<std::wstring> keys;
            labels.push_back(tr("自动（优先 XREAL）", "Automatic (prefer XREAL)"));
            keys.emplace_back();
            labels.push_back(tr("仅预览（不输出到眼镜）", "Preview only"));
            keys.emplace_back(L"__preview__");
            for (const auto& m : monitors_) {
                if (m.primary) continue;
                labels.push_back(monitorShortLabel(m));
                keys.push_back(m.key());
            }
            int selected = 0;
            for (size_t i = 0; i < keys.size(); ++i) {
                if (keys[i] == settings_.targetKey) { selected = (int)i; break; }
            }
            std::vector<const char*> ptrs;
            ptrs.reserve(labels.size());
            for (auto& l : labels) ptrs.push_back(l.c_str());
            ImGui::BeginDisabled(sessionRunning_);
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::Combo("##targetMonitor", &selected, ptrs.data(), (int)ptrs.size())) {
                settings_.targetKey = keys[(size_t)selected];
                settings_.outputRefreshHz = 0;
                saveSettings(settings_);
                refreshMonitors(false);
            }
            ImGui::EndDisabled();
            if (targetIndex_ < 0) {
                ImGui::TextColored(color4(kColWarn), "%s",
                                   tr("未检测到眼镜输出，当前仅预览。", "No glasses output detected; preview only."));
            }
        }

        ImGui::Spacing();
        {
            const bool running = sessionRunning_;
            const char* label = running ? tr("停止投影", "Stop projection")
                                        : (targetIndex_ >= 0 ? tr("开始投影", "Start projection")
                                                             : tr("开始追踪", "Start tracking"));
            ImVec2 textSize = ImGui::CalcTextSize(label);
            ImVec2 btnSize(contentW, 40.0f * s);
            if (running) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.46f, 0.14f, 0.18f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.59f, 0.19f, 0.24f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.70f, 0.25f, 0.30f, 1.0f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.55f, 0.63f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.68f, 0.77f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.29f, 0.78f, 0.86f, 1.0f));
            }
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
            if (ImGui::Button(label, btnSize)) toggleSession();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                ImGui::SetTooltip("%s", tr("快捷键 Ctrl+Alt+S 开始/停止投影", "Ctrl+Alt+S starts/stops projection"));
            }
            ImGui::PopStyleColor(4);
            (void)textSize;
        }

        if (sessionRunning_ && warmupActive_) {
            double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - warmupStart_).count();
            const float progress = (float)std::max(0.0, std::min(1.0, elapsed / (double)warmupSeconds_));
            ImGui::TextColored(color4(kColWarn), "%s", tr("正在校准 XREAL 传感器…", "Calibrating the XREAL sensor…"));
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, color4(kColAccent));
            ImGui::ProgressBar(progress, ImVec2(-FLT_MIN, 6.0f * s), nullptr);
            ImGui::PopStyleColor();
        }

        if (!errorBanner_.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(color4(kColDanger), "%s", wideToUtf8(errorBanner_).c_str());
            ImGui::PopTextWrapPos();
        }

        {
            const float gap = 6.0f * s;
            const float halfW = (contentW - gap) * 0.5f;
            const bool calibrating = driftCalibrating_;
            const bool canCalibrate = isSensorActive() && !warmupActive_ && sensorValid_;

            if (calibrating) {
                ImGui::BeginDisabled();
                if (ImGui::Button(tr("视角归中", "Recenter"), ImVec2(halfW, 32.0f * s))) recenter();
                ImGui::EndDisabled();
                ImGui::SameLine(0.0f, gap);
                if (ImGui::Button(tr("取消校准", "Cancel"), ImVec2(halfW, 32.0f * s))) {
                    cancelDriftCalibration(utf8ToWide(tr("漂移校准已取消", "Drift calibration cancelled")));
                }
            } else {
                if (ImGui::Button(tr("视角归中", "Recenter"), ImVec2(halfW, 32.0f * s))) recenter();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                    ImGui::SetTooltip("%s", tr("快捷键 Ctrl+Alt+R；也可以双击预览画面来归中。",
                                                "Ctrl+Alt+R, or double-click the preview to recenter."));
                }
                ImGui::SameLine(0.0f, gap);
                ImGui::BeginDisabled(!canCalibrate);
                const char* label = settings_.driftCalibrationValid ? tr("重新校准", "Recalibrate") : tr("漂移校准", "Calibrate");
                if (ImGui::Button(label, ImVec2(halfW, 32.0f * s))) startDriftCalibration();
                const char* tip = !isSensorActive()
                    ? tr("开始 XREAL 传感器投影后可校准漂移。", "Start projection with the XREAL sensor to calibrate drift.")
                    : (warmupActive_ ? tr("传感器就绪后可校准漂移。", "Wait until the sensor is ready.")
                                     : (!sensorValid_ ? tr("等待有效的传感器数据。", "Waiting for valid sensor data.")
                                                      : tr("保持头部静止 3 秒，测量并补偿陀螺仪漂移（Ctrl+Alt+D）。",
                                                           "Keep your head still for 3 seconds to measure and compensate gyro drift (Ctrl+Alt+D).")));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayNormal)) {
                    ImGui::SetTooltip("%s", tip);
                }
                ImGui::EndDisabled();
            }

            if (calibrating) {
                const double elapsed = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - driftCalibrationStart_).count();
                const float progress = (float)std::clamp(elapsed / (double)kDriftCalibrationSeconds, 0.0, 1.0);
                const float remaining = (float)std::max(0.0, (double)kDriftCalibrationSeconds - elapsed);
                ImGui::TextColored(color4(kColAccent), "%s %.1f s",
                                   tr("保持头部静止…", "Keep your head still…"), remaining);
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, color4(kColAccent));
                ImGui::ProgressBar(progress, ImVec2(-FLT_MIN, 6.0f * s), nullptr);
                ImGui::PopStyleColor();
            } else if (settings_.driftCalibrationValid) {
                if (ImGui::Checkbox(tr("启用漂移补偿", "Enable drift compensation"), &settings_.driftCompensation)) {
                    saveSettings(settings_);
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                    const Vec3 sensorBias{settings_.driftBiasX, settings_.driftBiasY, settings_.driftBiasZ};
                    const Vec3 cameraBias = sensorToWorldQuat().rotate(sensorBias);
                    char ratesTip[320]{};
                    snprintf(ratesTip, sizeof(ratesTip), "%s\n%s %.2f°/s  %s %.2f°/s  %s %.2f°/s",
                             tr("校准姿态下的估计漂移：", "Estimated drift at the calibration pose:"),
                             tr("偏航", "Yaw"), radToDeg(cameraBias.y),
                             tr("俯仰", "Pitch"), radToDeg(cameraBias.x),
                             tr("横滚", "Roll"), -radToDeg(cameraBias.z));
                    ImGui::SetTooltip("%s", ratesTip);
                }
            }
        }
        }

        // Global hotkey configuration.
        if (section(tr("快捷键 / HOTKEYS", "HOTKEYS"), "##secHotkeys", 1)) {
            if (hotkeyCaptureAction_ >= 0) {
                const std::string captureTitle = std::string(tr("设置快捷键：", "Set hotkey: ")) +
                                               hotkeyActionLabel(hotkeyCaptureAction_);
                ImGui::TextColored(color4(kColAccent), "%s", captureTitle.c_str());
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(color4(kColMuted), "%s",
                                   tr("请按下新的组合键（至少一个 Ctrl/Alt/Shift/Win，或 F1-F24）。Esc 取消。",
                                      "Press the new combination (at least one Ctrl/Alt/Shift/Win, or F1-F24). Esc cancels."));
                if (!hotkeyCaptureMessage_.empty()) {
                    ImGui::TextColored(color4(kColDanger), "%s", wideToUtf8(hotkeyCaptureMessage_).c_str());
                }
                ImGui::TextColored(color4(kColFaint), "%s",
                                   tr("录入期间原有快捷键暂时停用；若按键无反应，该组合可能已被其他程序占用。",
                                      "Existing hotkeys are suspended while recording. If nothing happens, the combination may be taken by another program."));
                ImGui::PopTextWrapPos();
                if (ImGui::Button(tr("取消##hotkeyCapture", "Cancel##hotkeyCapture"))) cancelHotkeyCapture();
            } else {
                bool anyHotkeyError = false;
                for (const auto& error : hotkeyErrors_) if (!error.empty()) anyHotkeyError = true;
                if (anyHotkeyError) {
                    ImGui::TextColored(color4(kColDanger), "%s", tr("部分快捷键冲突或未生效",
                                                                     "Some hotkeys are unavailable"));
                    ImGui::SameLine();
                    if (ImGui::SmallButton(tr("重试##hotkeyRetry", "Retry##hotkeyRetry"))) retryHotkeys();
                }
                for (int i = 0; i < kHotkeyActionCount; ++i) {
                    if (i > 0) ImGui::Separator();
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(hotkeyActionLabel(i));
                    ImGui::SameLine(0.0f, 8.0f * s);

                    const bool disabledKey = settings_.hotkeyKeys[(size_t)i] == 0;
                    const bool hasError = !hotkeyErrors_[(size_t)i].empty();
                    const std::string combo = disabledKey
                                                  ? tr("未设置", "Not set")
                                                  : formatHotkey(settings_.hotkeyMods[(size_t)i],
                                                                 settings_.hotkeyKeys[(size_t)i]);
                    char comboLabel[128]{};
                    snprintf(comboLabel, sizeof(comboLabel), "%s##hkCombo%d", combo.c_str(), i);
                    const bool pushComboColor = hasError || disabledKey;
                    if (hasError) ImGui::PushStyleColor(ImGuiCol_Text, color4(kColDanger));
                    else if (disabledKey) ImGui::PushStyleColor(ImGuiCol_Text, color4(kColFaint));
                    if (ImGui::Button(comboLabel)) beginHotkeyCapture(i);
                    if (pushComboColor) ImGui::PopStyleColor(1);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("%s", tr("点击更改快捷键", "Click to change the hotkey"));
                    }
                    if (!disabledKey) {
                        ImGui::SameLine();
                        char clearLabel[64]{};
                        snprintf(clearLabel, sizeof(clearLabel), "%s##hkClear%d", tr("清除", "Clear"), i);
                        if (ImGui::SmallButton(clearLabel)) clearHotkey(i);
                    }
                    if (hasError) {
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextColored(color4(kColDanger), "%s",
                                           wideToUtf8(hotkeyErrors_[(size_t)i]).c_str());
                        ImGui::PopTextWrapPos();
                    }
                }
            }
        }

        // Layout controls.
        if (section(tr("屏幕布局 / LAYOUT", "LAYOUT"), "##secLayout", 2)) {
            const bool ultrawide = settings_.aspectMode != 0;
            const float gap = 6.0f * s;
            const float bw = (contentW - gap * 2.0f) / 3.0f;
            ImGui::BeginDisabled(ultrawide);
            const int counts[3] = {1, 2, 3};
            for (int i = 0; i < 3; ++i) {
                if (i) ImGui::SameLine(0.0f, gap);
                const bool selected = !ultrawide && settings_.screenCount == counts[i];
                drawRoundedTextButtonStyle(selected, s);
                char label[64]{};
                snprintf(label, sizeof(label), "%s##count%d", counts[i] == 1 ? tr("1 屏", "1 screen")
                                                                             : (counts[i] == 2 ? tr("2 屏", "2 screens")
                                                                                               : tr("3 屏", "3 screens")), i);
                if (ImGui::Button(label, ImVec2(bw, 31.0f * s))) {
                    settings_.screenCount = counts[i];
                    sourcesDirty_ = true;
                    saveSettings(settings_);
                }
                popButtonStyle();
            }
            ImGui::EndDisabled();
            ImGui::Spacing();
            const int aspects[3] = {0, 1, 2};
            for (int i = 0; i < 3; ++i) {
                if (i) ImGui::SameLine(0.0f, gap);
                const bool selected = settings_.aspectMode == aspects[i];
                drawRoundedTextButtonStyle(selected, s);
                const char* label = i == 0 ? tr("16:9##aspect", "16:9##aspect")
                                          : (i == 1 ? tr("21:9##aspect", "21:9##aspect") : tr("32:9##aspect", "32:9##aspect"));
                if (ImGui::Button(label, ImVec2(bw, 31.0f * s))) {
                    settings_.aspectMode = aspects[i];
                    saveSettings(settings_);
                }
                popButtonStyle();
            }
            if (ultrawide) {
                tinyText(tr("超宽屏只显示 1 个虚拟屏幕。", "Ultrawide layouts use one virtual screen."), kColFaint);
            }
        }
        ImGui::Spacing();
        {
            float d = settings_.distanceM;
            float z = settings_.size;
            float c = settings_.curvatureDeg;
            float g = settings_.gapM;
            bool released = false;
            released |= sliderRow(tr("屏幕距离", "Distance"), "##distance", &d, 1.5f, 9.0f, "%.1f m",
                                  tr("虚拟屏幕到眼睛的距离，范围 1.5–9 m。", "Distance from your eyes to the virtual screens (1.5–9 m)."));
            released |= sliderRow(tr("屏幕尺寸", "Size"), "##size", &z, 1.0f, 3.5f, "%.1f×",
                                  tr("以 16:9 屏幕高度为基准缩放，范围 1–3.5 倍。", "Scales the 16:9 screen height (1–3.5x)."));
            released |= sliderRow(tr("曲率", "Curvature"), "##curvature", &c, 0.0f, 180.0f, "%.0f°",
                                  tr("0° 为平面，数值越大越环绕。", "0° is flat; larger values wrap the screen around you."));
            released |= sliderRow(tr("屏幕间隔", "Gap"), "##gap", &g, 0.0f, 0.3f, "%.2f m",
                                  tr("相邻 16:9 屏幕之间的空隙，范围 0–0.3 m。", "Space between adjacent 16:9 screens (0–0.3 m)."));
            settings_.distanceM = d;
            settings_.size = z;
            settings_.curvatureDeg = c;
            settings_.gapM = g;
            if (released) saveSettings(settings_);
            if (ImGui::SmallButton(tr("恢复默认布局", "Reset layout"))) {
                settings_.distanceM = 2.5f;
                settings_.size = 1.0f;
                settings_.curvatureDeg = 0.0f;
                settings_.gapM = 0.1f;
                saveSettings(settings_);
            }
        }

        // Head-tracking sensitivity and view stabilization.
        if (section(tr("头部跟踪 / HEAD TRACKING", "HEAD TRACKING"), "##secTracking", 3)) {
            const float gap = 6.0f * s;
            const float sensW = (contentW - gap * 2.0f) / 3.0f;
            auto sensColumn = [&](const char* label, const char* id, float* value, const char* tip) {
                ImGui::BeginGroup();
                ImGui::TextColored(color4(kColMuted), "%s", label);
                ImGui::SameLine();
                ImGui::TextColored(color4(kColAccent), "%.2f×", *value);
                ImGui::SetNextItemWidth(sensW);
                ImGui::SliderFloat(id, value, 0.0f, kMaxTrackingSensitivity, "",
                                   ImGuiSliderFlags_AlwaysClamp);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                    ImGui::SetTooltip("%s", tip);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) saveSettings(settings_);
                ImGui::EndGroup();
            };
            sensColumn(tr("偏航", "Yaw"), "##sensYaw", &settings_.yawSensitivity,
                       tr("偏航（左右转头）的增益。1.00× 为原始比例，0 表示禁用该方向。",
                          "Yaw (left/right turn) gain. 1.00x is the original rotation; 0 disables this axis."));
            ImGui::SameLine(0.0f, gap);
            sensColumn(tr("俯仰", "Pitch"), "##sensPitch", &settings_.pitchSensitivity,
                       tr("俯仰（上下点头）的增益。1.00× 为原始比例，0 表示禁用该方向。",
                          "Pitch (nodding) gain. 1.00x is the original rotation; 0 disables this axis."));
            ImGui::SameLine(0.0f, gap);
            sensColumn(tr("横滚", "Roll"), "##sensRoll", &settings_.rollSensitivity,
                       tr("横滚（左右歪头）的增益。1.00× 为原始比例，0 表示禁用该方向。",
                          "Roll (head tilt) gain. 1.00x is the original rotation; 0 disables this axis."));

            ImGui::Spacing();
            float stabPercent = clampf(settings_.stabilization, 0.0f, 1.0f) * 100.0f;
            const bool stabReleased = sliderRow(
                tr("画面防抖", "Stabilization"), "##stabilization", &stabPercent, 0.0f, 100.0f, "%.0f%%",
                tr("数值越大画面越稳定，但跟随头部转动会稍慢；0% 为原始响应。",
                   "Higher values stabilize the view but add a little follow lag; 0% is the original response."));
            settings_.stabilization = clampf(stabPercent * 0.01f, 0.0f, 1.0f);
            if (stabReleased) saveSettings(settings_);
        }

        // Input source controls.
        if (section(tr("输入源 / SOURCES", "SOURCES"), "##secSources", 4)) {
            const int count = settings_.aspectMode == 0 ? std::max(1, std::min(3, settings_.screenCount)) : 1;
            for (int i = 0; i < count; ++i) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(tr("屏幕", "Screen"));
                ImGui::SameLine();
                ImGui::TextColored(color4(kColAccent), "%d", i + 1);
                std::vector<std::string> labels;
                std::vector<std::wstring> keys;
                {
                    std::string autoLabel = tr("自动", "Auto");
                    const int effective = effectiveSourceMonitor_[(size_t)i];
                    if (effective >= 0 && effective < (int)monitors_.size()) {
                        autoLabel += tr(" → ", " → ") + wideToUtf8(monitors_[(size_t)effective].friendlyName);
                    } else {
                        autoLabel += tr(" → 测试图案", " → test pattern");
                    }
                    labels.push_back(autoLabel);
                }
                keys.emplace_back();
                for (const auto& m : monitors_) {
                    if (m.index == targetIndex_) continue;
                    labels.push_back(monitorShortLabel(m));
                    keys.push_back(m.key());
                }
                labels.push_back(tr("测试图案", "Test pattern"));
                keys.emplace_back(L"__pattern__");
                labels.push_back(tr("全黑", "Black"));
                keys.emplace_back(L"__black__");
                int selected = 0;
                for (size_t k = 0; k < keys.size(); ++k) {
                    if (keys[k] == settings_.sourceKeys[(size_t)i]) { selected = (int)k; break; }
                }
                std::vector<const char*> ptrs;
                ptrs.reserve(labels.size());
                for (auto& l : labels) ptrs.push_back(l.c_str());
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-FLT_MIN);
                char id[32]{};
                snprintf(id, sizeof(id), "##source%d", i);
                if (ImGui::Combo(id, &selected, ptrs.data(), (int)ptrs.size())) {
                    settings_.sourceKeys[(size_t)i] = keys[(size_t)selected];
                    sourcesDirty_ = true;
                    saveSettings(settings_);
                }
                const std::wstring capErr = renderer_.screenError(i);
                if (!capErr.empty()) {
                    tinyText(wideToUtf8(capErr), kColDanger);
                }
            }
            if (sensorProbed_ == false && settings_.trackerMode != (int)TrackerMode::Simulator) {
                ImGui::Spacing();
                ImGui::TextColored(color4(kColWarn), "%s", tr("AirAPI 不可用：", "AirAPI unavailable: "));
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextWrapped("%s", wideToUtf8(sensorInitError_).c_str());
                ImGui::PopTextWrapPos();
            }
        }

        // Keeps the sidebar tall enough that the scrollbar appears only when it
        // is actually needed.
        ImGui::Spacing();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

void App::drawPreviewPanel(Layout& layout, ImDrawList* dl) {
    const float s = layout.scale;
    ImVec2 p0(layout.panelX, layout.panelY);
    ImVec2 p1(layout.panelX + layout.panelW, layout.panelY + layout.panelH);
    dl->AddRectFilled(p0, p1, kColPanel, 13.0f * s);
    dl->AddRect(p0, p1, kColPanelBorder, 13.0f * s, 0, 1.0f * s);
    ImFont* font = ImGui::GetFont();
    dl->AddRectFilled(ImVec2(p0.x + 18.0f * s, p0.y + 19.0f * s),
                      ImVec2(p0.x + 21.0f * s, p0.y + 32.0f * s), kColAccent);
    dl->AddText(font, 12.5f * s, ImVec2(p0.x + 28.0f * s, p0.y + 17.0f * s), kColAccent,
                tr("空间预览 / SPATIAL PREVIEW", "SPATIAL PREVIEW"));
    const char* sourceInfo = tr("实时画面来自已连接的显示输出", "Live view of the selected display outputs");
    const ImVec2 si = font->CalcTextSizeA(10.5f * s, FLT_MAX, 0.0f, sourceInfo);
    dl->AddText(font, 10.5f * s, ImVec2(p1.x - 18.0f * s - si.x, p0.y + 18.0f * s), kColFaint, sourceInfo);

    ImVec2 i0(layout.imageX, layout.imageY);
    ImVec2 i1(layout.imageX + layout.imageW, layout.imageY + layout.imageH);
    if (renderer_.previewSrv()) {
        const ImTextureID tex = (ImTextureID)(uintptr_t)renderer_.previewSrv();
        dl->AddImageRounded(tex, i0, i1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 8.0f * s);
        dl->AddRect(i0, i1, IM_COL32(45, 68, 101, 255), 8.0f * s, 0, 1.0f * s);
    } else {
        dl->AddRectFilled(i0, i1, IM_COL32(5, 8, 14, 255), 8.0f * s);
        dl->AddText(font, 13.0f * s, ImVec2(i0.x + 20.0f * s, i0.y + 20.0f * s), kColMuted,
                    tr("正在初始化 Direct3D…", "Initializing Direct3D…"));
    }

    // Overlay chips inside the preview.
    dl->PushClipRect(i0, i1, true);
    auto pill = [&](const std::string& text, ImVec2 at, ImU32 dot, bool alignRight) -> ImVec2 {
        const float fpx = 11.0f * s;
        const ImVec2 ts = font->CalcTextSizeA(fpx, FLT_MAX, 0.0f, text.c_str());
        const float h = 24.0f * s;
        const float pad = 9.0f * s;
        const float w = pad * 2.0f + 6.0f * s + ts.x;
        const ImVec2 pos(alignRight ? at.x - w : at.x, at.y);
        const ImVec2 end(pos.x + w, pos.y + h);
        dl->AddRectFilled(pos, end, IM_COL32(7, 13, 24, 205), h * 0.5f);
        dl->AddRect(pos, end, IM_COL32(45, 67, 101, 220), h * 0.5f, 0, 1.0f * s);
        if (dot) dl->AddCircleFilled(ImVec2(pos.x + pad + 3.0f * s, pos.y + h * 0.5f), 3.0f * s, dot);
        dl->AddText(font, fpx, ImVec2(pos.x + pad + 6.0f * s + 3.0f * s, pos.y + (h - ts.y) * 0.5f), kColText, text.c_str());
        return ImVec2(end.x, end.y);
    };

    std::string liveLabel = sessionRunning_ ? tr("投影中", "Projecting") : tr("预览", "Preview");
    pill(liveLabel, ImVec2(i0.x + 12.0f * s, i0.y + 12.0f * s),
         sessionRunning_ ? kColGood : kColAccent, false);

    std::string targetText;
    if (targetIndex_ >= 0) targetText = wideToUtf8(monitors_[(size_t)targetIndex_].friendlyName) + " · " +
                                          std::to_string(renderer_.targetWidth()) + "×" +
                                          std::to_string(renderer_.targetHeight());
    else targetText = tr("仅预览，不输出到眼镜", "Preview only");
    pill(targetText, ImVec2(i1.x - 12.0f * s, i0.y + 12.0f * s), targetIndex_ >= 0 ? kColGood : kColFaint, true);

    const char* hint = isSensorActive()
        ? tr("XREAL 传感器控制视角 · Ctrl+Alt+R 归中", "XREAL sensor controls the view · Ctrl+Alt+R recenters")
        : tr("右键拖动模拟头部 · Shift+右键横滚 · 双击归中", "Right-drag to simulate head motion · Shift+right-drag rolls · double-click recenters");
    pill(hint, ImVec2(i0.x + 12.0f * s, i1.y - 38.0f * s), 0, false);

    // Live/test/black source summary.
    int liveScreens = 0;
    int blackScreens = 0;
    const int count = settings_.aspectMode == 0 ? std::max(1, std::min(3, settings_.screenCount)) : 1;
    for (int i = 0; i < count; ++i) {
        if (renderer_.screenUsingBlack(i)) ++blackScreens;
        else if (!renderer_.screenUsingPattern(i)) ++liveScreens;
    }
    std::string sourceSummary = std::to_string(liveScreens) + " " + tr("路实时", "live") + " · " +
                                std::to_string(count - liveScreens - blackScreens) + " " + tr("路测试", "test");
    if (blackScreens > 0) {
        sourceSummary += " · " + std::to_string(blackScreens) + " " + tr("路全黑", "black");
    }
    pill(sourceSummary, ImVec2(i1.x - 12.0f * s, i1.y - 38.0f * s), 0, true);

    // Toast.
    auto now = std::chrono::steady_clock::now();
    if (!toastText_.empty() && now < toastUntil_) {
        const std::string toast = wideToUtf8(toastText_);
        const ImVec2 ts = font->CalcTextSizeA(12.0f * s, FLT_MAX, 0.0f, toast.c_str());
        const float w = ts.x + 36.0f * s;
        const float h = 34.0f * s;
        const ImVec2 tp(i0.x + (layout.imageW - w) * 0.5f, i0.y + 52.0f * s);
        const ImVec2 te(tp.x + w, tp.y + h);
        dl->AddRectFilled(tp, te, IM_COL32(8, 20, 33, 235), h * 0.5f);
        dl->AddRect(tp, te, IM_COL32(47, 115, 133, 255), h * 0.5f, 0, 1.0f * s);
        dl->AddText(font, 12.0f * s, ImVec2(tp.x + 18.0f * s, tp.y + (h - ts.y) * 0.5f), kColText, toast.c_str());
    }
    dl->PopClipRect();

    // Footer.
    ImVec2 wp = ImGui::GetWindowPos();
    dl->AddText(font, 10.5f * s, ImVec2(wp.x + layout.margin, wp.y + layout.height - 20.0f * s), kColFaint,
                tr("基于 PhoenixHeadTracker 的 AirAPI 数据接口 · GPL-3.0", "Built on the PhoenixHeadTracker AirAPI interface · GPL-3.0"));
    const char* ver = "v0.1.8";
    const ImVec2 vs = font->CalcTextSizeA(10.5f * s, FLT_MAX, 0.0f, ver);
    dl->AddText(font, 10.5f * s, ImVec2(wp.x + layout.width - layout.margin - vs.x, wp.y + layout.height - 20.0f * s),
                kColFaint, ver);

    // Interactions.
    const ImGuiIO& io = ImGui::GetIO();
    const bool hovered = ImGui::IsMouseHoveringRect(i0, i1);
    const bool popupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (hovered && !popupOpen) {
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            recenter();
        } else if (!isSensorActive() && ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            float dyaw = -io.MouseDelta.x * 0.12f;
            float dpitch = -io.MouseDelta.y * 0.12f;
            simYawDeg_ += dyaw;
            simPitchDeg_ = clampf(simPitchDeg_ + dpitch, -80.0f, 80.0f);
            if (io.KeyShift) simRollDeg_ = clampf(simRollDeg_ + io.MouseDelta.x * 0.08f, -60.0f, 60.0f);
            while (simYawDeg_ > 180.0f) simYawDeg_ -= 360.0f;
            while (simYawDeg_ < -180.0f) simYawDeg_ += 360.0f;
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        }
    }
}

void App::drawFloatingPanel(ImDrawList* dl, ImVec2 origin, float width, float height) {
    const float s = uiScale_ > 0.1f ? uiScale_ : 1.0f;
    ImFont* font = ImGui::GetFont();
    const float toolbarH = 48.0f * s;
    const float pad = 10.0f * s;
    const float gap = 8.0f * s;
    const ImGuiStyle& style = ImGui::GetStyle();

    dl->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + toolbarH), IM_COL32(9, 14, 24, 255));
    dl->AddLine(ImVec2(origin.x, origin.y + toolbarH - 0.5f),
                ImVec2(origin.x + width, origin.y + toolbarH - 0.5f), IM_COL32(30, 46, 72, 255), 1.0f);

    const char* title = tr("设置", "Settings");
    const ImVec2 titleSize = font->CalcTextSizeA(12.0f * s, FLT_MAX, 0.0f, title);
    const char* topmostLabel = tr("置顶", "Topmost");
    const char* collapseLabel = tr("收起", "Collapse");
    const char* backLabel = tr("返回主窗口", "Back");

    const ImVec2 topmostText = ImGui::CalcTextSize(topmostLabel);
    const float checkboxW = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + topmostText.x;
    const float collapseW = ImGui::CalcTextSize(collapseLabel).x + style.FramePadding.x * 2.0f;
    const float backW = ImGui::CalcTextSize(backLabel).x + style.FramePadding.x * 2.0f;
    const float buttonsW = collapseW + gap + backW;
    const bool showTitle = pad * 2.0f + titleSize.x + 12.0f * s + checkboxW + gap + buttonsW <= width;
    const float controlY = origin.y + (toolbarH - ImGui::GetFrameHeight()) * 0.5f;
    const float checkboxX = showTitle ? origin.x + pad + titleSize.x + 12.0f * s : origin.x + pad;
    const float backX = origin.x + width - pad - backW;
    const float collapseX = backX - gap - collapseW;

    if (showTitle) {
        dl->AddText(font, 12.0f * s, ImVec2(origin.x + pad, origin.y + (toolbarH - titleSize.y) * 0.5f),
                    kColAccent, title);
    }

    bool collapseClicked = false;
    bool backClicked = false;
    ImGui::BeginDisabled(hotkeyCaptureAction_ >= 0);

    ImGui::SetCursorScreenPos(ImVec2(checkboxX, controlY));
    if (ImGui::Checkbox(topmostLabel, &settings_.floatingTopmost)) {
        saveSettings(settings_);
        applyFloatingTopmost();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::SetTooltip("%s", tr("悬浮窗始终显示在其他窗口上方", "Keep the floating window above other windows"));
    }

    ImGui::SetCursorScreenPos(ImVec2(collapseX, controlY));
    if (ImGui::Button(collapseLabel)) collapseClicked = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::SetTooltip("%s", tr("收起为可拖动的悬浮图标", "Collapse to a draggable floating icon"));
    }

    ImGui::SetCursorScreenPos(ImVec2(backX, controlY));
    if (ImGui::Button(backLabel)) backClicked = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::SetTooltip("%s", tr("返回主工作区", "Return to the main workspace"));
    }

    ImGui::EndDisabled();

    if (collapseClicked) {
        collapseFloatingToIcon();
        return;
    }
    if (backClicked) {
        leaveFloatingMode();
        return;
    }

    const float sideMargin = 10.0f * s;
    Layout fl;
    fl.scale = s;
    fl.width = width;
    fl.height = height;
    fl.headerH = toolbarH;
    fl.margin = sideMargin;
    fl.sidebarX = origin.x + sideMargin;
    fl.sidebarY = origin.y + toolbarH + 8.0f * s;
    fl.sidebarW = width - sideMargin * 2.0f;
    fl.sidebarH = height - toolbarH - 8.0f * s - sideMargin;
    if (fl.sidebarW > 0.0f && fl.sidebarH > 0.0f) drawSidebar(fl);
}

void App::drawFloatingIcon(ImDrawList* dl, ImVec2 origin, float width, float height) {
    const float s = uiScale_ > 0.1f ? uiScale_ : 1.0f;
    const ImVec2 center(origin.x + width * 0.5f, origin.y + height * 0.5f);
    const float radius = std::min(width, height) * 0.46f;
    const bool hovered = ImGui::IsMouseHoveringRect(origin, ImVec2(origin.x + width, origin.y + height));

    dl->AddCircleFilled(center, radius, IM_COL32(9, 14, 24, 255), 64);
    dl->AddCircle(center, radius * 0.93f, hovered ? kColText : kColAccent, 64, 3.0f * s);
    dl->AddCircleFilled(ImVec2(center.x + radius * 0.04f, center.y - radius * 0.04f), radius * 0.15f,
                        kColText, 24);
    dl->AddLine(ImVec2(center.x - radius * 0.48f, center.y + radius * 0.35f),
                ImVec2(center.x + radius * 0.50f, center.y - radius * 0.38f), kColAccent, 2.4f * s);
    dl->AddCircleFilled(ImVec2(center.x + radius * 0.67f, center.y - radius * 0.50f), radius * 0.10f,
                        kColAccent, 16);
}

void App::drawUi() {
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                   ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoSavedSettings;
    ImGui::Begin("##NebulaRoot", nullptr, flags);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetWindowPos();
    const float workW = viewport->WorkSize.x;
    const float workH = viewport->WorkSize.y;
    dl->AddRectFilledMultiColor(p, ImVec2(p.x + workW, p.y + workH),
                                IM_COL32(10, 16, 27, 255), IM_COL32(11, 19, 32, 255),
                                IM_COL32(4, 7, 12, 255), IM_COL32(5, 8, 14, 255));
    if (floatingMode_) {
        if (floatingCollapsed_) drawFloatingIcon(dl, p, workW, workH);
        else drawFloatingPanel(dl, p, workW, workH);
    } else {
        Layout layout = computeLayout(workW, workH);
        drawHeader(layout, dl);
        drawSidebar(layout);
        drawPreviewPanel(layout, dl);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    fps_ = io.Framerate;
}

int App::run() {
    auto frameTargetFps = [&]() {
        int fps = 60;
        if (sessionRunning_ && renderer_.targetActive()) {
            if (const MonitorInfo* m = renderer_.targetMonitor()) fps = std::max(30, std::min(120, m->refreshHz));
        }
        return fps;
    };
    auto paceFrame = [&](std::chrono::steady_clock::time_point frameStart) {
        const auto budget = std::chrono::duration<double>(1.0 / (double)frameTargetFps());
        const auto spent = std::chrono::steady_clock::now() - frameStart;
        if (spent < budget) std::this_thread::sleep_for(budget - spent);
    };
    MSG msg{};
    while (!quit_) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) quit_ = true;
        }
        if (quit_) break;

        if (pendingResizeW_ && pendingResizeH_) {
            if (!renderer_.resizeMain(pendingResizeW_, pendingResizeH_)) errorBanner_ = renderer_.lastError();
            pendingResizeW_ = pendingResizeH_ = 0;
        }
        if (pendingDisplayChange_) {
            pendingDisplayChange_ = false;
            onDisplayChanged();
        }

        const auto now = std::chrono::steady_clock::now();
        float dt = firstFrame_ ? (1.0f / 60.0f) : std::chrono::duration<float>(now - lastFrameTime_).count();
        lastFrameTime_ = now;
        firstFrame_ = false;
        if (dt > 0.1f) dt = 0.1f;

        if (minimized_) {
            updateTracking(dt);
            renderer_.updateSources();
            if (sessionRunning_ && renderer_.targetActive()) {
                if (!renderer_.renderTarget(smoothedCamera_, settings_)) {
                    errorBanner_ = renderer_.lastError();
                    stopSession();
                }
                paceFrame(now);
            } else {
                Sleep(10);
            }
            continue;
        }

        RECT cr{};
        GetClientRect(mainHwnd_, &cr);
        clientW_ = (UINT)std::max<LONG>(0, cr.right - cr.left);
        clientH_ = (UINT)std::max<LONG>(0, cr.bottom - cr.top);
        if (clientW_ == 0 || clientH_ == 0) {
            Sleep(10);
            continue;
        }

        updateTracking(dt);
        if (sourcesDirty_) updateSourceSelection();
        renderer_.updateSources();

        if (sessionRunning_ && renderer_.targetActive()) {
            if (!renderer_.renderTarget(smoothedCamera_, settings_)) {
                errorBanner_ = renderer_.lastError();
                stopSession();
            }
        }

        if (!floatingMode_) {
            const Layout layout = computeLayout((float)clientW_, (float)clientH_);
            renderer_.renderPreview(layout.previewTexW, layout.previewTexH, smoothedCamera_, settings_);
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        drawUi();
        ImGui::Render();
        if (renderer_.mainRtv()) {
            ID3D11RenderTargetView* rtv = renderer_.mainRtv();
            ID3D11DeviceContext* ctx = renderer_.context();
            ctx->OMSetRenderTargets(1, &rtv, nullptr);
            const float clear[4] = {0.03f, 0.045f, 0.07f, 1.0f};
            ctx->ClearRenderTargetView(rtv, clear);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            if (screenshotMode_) {
                ++screenshotFrames_;
                if (screenshotFrames_ >= 90) {
                    ID3D11RenderTargetView* nullRtv = nullptr;
                    ctx->OMSetRenderTargets(1, &nullRtv, nullptr);
                    std::wstring err;
                    if (!renderer_.saveMainBmp(screenshotPath_, &err)) {
                        MessageBoxW(mainHwnd_, err.c_str(), L"Nebula Open - screenshot failed", MB_ICONERROR);
                    }
                    // Keep screenshotMode_ set so shutdown() will not persist the
                    // temporary demo settings used for the screenshot.
                    quit_ = true;
                }
            }
        }
        if (!renderer_.presentMain()) {
            errorBanner_ = renderer_.lastError();
            break;
        }
        if (!quit_) paceFrame(now);
    }
    return 0;
}

} // namespace nebula





