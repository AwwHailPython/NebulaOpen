// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "renderer.h"
#include "settings.h"
#include "tracker.h"

#include <windows.h>
#include "imgui.h"
#include <array>
#include <chrono>
#include <string>
#include <vector>

namespace nebula {

class App {
public:
    bool init(HINSTANCE instance, const std::wstring& screenshotPath = {}, int screenshotPreset = 0);
    int run();
    void shutdown();

    // Window messages are forwarded from the static window procedure.
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
    // Runs before ImGui's Win32 backend so hotkey capture can swallow keys.
    bool preHandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    struct Layout {
        float width = 0, height = 0, scale = 1;
        float headerH = 0;
        float margin = 0;
        float sidebarX = 0, sidebarY = 0, sidebarW = 0, sidebarH = 0;
        float panelX = 0, panelY = 0, panelW = 0, panelH = 0;
        float imageX = 0, imageY = 0, imageW = 0, imageH = 0;
        int previewTexW = 1280, previewTexH = 720;
    };

    bool createWindows();
    void initializeImGui();
    void initializeStyle();
    float computeUiScale() const;
    Layout computeLayout(float width, float height) const;
    void loadFonts();

    void refreshMonitors(bool initial);
    int chooseTargetMonitor() const;
    void applyTargetMonitor();
    void applyOutputRefreshRate();
    void updateSourceSelection();
    const MonitorInfo* monitorByKey(const std::wstring& key) const;

    void toggleSession();
    bool startSession();
    void stopSession();
    void recenter();
    void updateTracking(float dt);
    void onDisplayChanged();
    bool isSensorActive() const;
    void resetTrackingReference(const Quat& raw, std::chrono::steady_clock::time_point now);

    void startDriftCalibration();
    void cancelDriftCalibration(const std::wstring& toast);
    bool processDriftCalibration(std::chrono::steady_clock::time_point now);

    void unregisterHotkeys();
    bool registerHotkeysFromArrays(const std::array<int, 3>& mods, const std::array<int, 3>& keys,
                                   std::array<std::wstring, 3>& errors);
    void retryHotkeys();
    void beginHotkeyCapture(int action);
    void finishHotkeyCapture(int mods, int vk);
    void cancelHotkeyCapture();
    void clearHotkey(int action);

    void enterFloatingMode();
    void leaveFloatingMode();
    void collapseFloatingToIcon();
    void expandFloatingFromIcon();
    void applyFloatingTopmost();
    bool handleFloatingIconInput(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void drawFloatingPanel(ImDrawList* dl, ImVec2 origin, float width, float height);
    void drawFloatingIcon(ImDrawList* dl, ImVec2 origin, float width, float height);

    void drawUi();
    void drawHeader(Layout& layout, ImDrawList* dl);
    void drawSidebar(Layout& layout);
    void drawPreviewPanel(Layout& layout, ImDrawList* dl);
    void showToast(const std::wstring& text);

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    HINSTANCE instance_ = nullptr;
    HWND mainHwnd_ = nullptr;
    HWND targetHwnd_ = nullptr;
    bool quit_ = false;
    bool minimized_ = false;
    bool targetShown_ = false;
    UINT pendingResizeW_ = 0, pendingResizeH_ = 0;
    bool pendingDisplayChange_ = false;
    bool imGuiReady_ = false;

    Renderer renderer_;
    Settings settings_;
    std::vector<MonitorInfo> monitors_;
    int targetIndex_ = -1;
    std::array<int, 3> effectiveSourceMonitor_ = {-1, -1, -1};
    bool sourcesDirty_ = true;
    bool forceTestPatterns_ = false;

    AirSensor sensor_;
    bool sensorProbed_ = false;
    bool hidPresent_ = false;
    std::wstring sensorInitError_;

    bool sessionRunning_ = false;
    TrackerMode activeTrackerMode_ = TrackerMode::Simulator;
    bool warmupActive_ = false;
    std::chrono::steady_clock::time_point warmupStart_{};
    float warmupSeconds_ = 4.0f;
    SensorFrame latestSensor_;
    bool sensorValid_ = false;

    // Incremental orientation tracking. Integrating raw body-frame increments
    // lets us remove an estimated gyro drift bias without disturbing the
    // reference orientation.
    Quat lastRawQuat_;
    std::chrono::steady_clock::time_point lastRawTime_{};
    bool hasTrackingReference_ = false;
    Quat integratedRelative_ = Quat::identity();

    bool driftCalibrating_ = false;
    std::chrono::steady_clock::time_point driftCalibrationStart_{};
    bool driftCalibrationHasPrev_ = false;
    Quat driftCalibrationPrevQuat_;
    std::chrono::steady_clock::time_point driftCalibrationPrevTime_{};
    DriftEstimator driftEstimator_;

    float simYawDeg_ = 0.0f;
    float simPitchDeg_ = 0.0f;
    float simRollDeg_ = 0.0f;
    Quat smoothedCamera_ = Quat::identity();
    std::chrono::steady_clock::time_point lastFrameTime_{};
    bool firstFrame_ = true;

    float uiScale_ = 1.0f;
    ImVector<ImWchar> glyphRanges_;
    std::wstring errorBanner_;
    std::array<std::wstring, 3> hotkeyErrors_{};
    std::wstring hotkeyCaptureMessage_;
    int hotkeyCaptureAction_ = -1;
    std::wstring toastText_;
    std::chrono::steady_clock::time_point toastUntil_{};
    float fps_ = 0.0f;
    UINT clientW_ = 0, clientH_ = 0;

    // Floating settings mode. The main window switches between its normal
    // workspace and a compact, optionally always-on-top control panel. The
    // panel can be collapsed to a small draggable icon (same HWND).
    bool floatingMode_ = false;
    bool floatingCollapsed_ = false;
    bool hasFloatingRect_ = false;
    RECT floatingRect_{};
    bool hasFloatingIconRect_ = false;
    RECT floatingIconRect_{};
    WINDOWPLACEMENT normalPlacement_{};
    LONG_PTR normalStyle_ = 0;
    LONG_PTR normalExStyle_ = 0;
    bool iconMouseDown_ = false;
    bool iconDragged_ = false;
    POINT iconDragStartCursor_{};
    RECT iconDragStartWindow_{};

    bool timerPeriodSet_ = false;
    bool screenshotMode_ = false;
    int screenshotPreset_ = 0;
    std::wstring screenshotPath_;
    int screenshotFrames_ = 0;
};

} // namespace nebula
