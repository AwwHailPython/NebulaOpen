// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <string>

namespace nebula {

enum class AspectMode : int {
    Widescreen16x9 = 0,
    Ultrawide21x9 = 1,
    Ultrawide32x9 = 2,
};

enum class TrackerMode : int {
    Auto = 0,
    AirApi = 1,
    Simulator = 2,
};

constexpr float kMaxTrackingSensitivity = 3.0f;
constexpr float kMaxDriftBiasRadPerSec = 0.40f;

struct Settings {
    int screenCount = 1;                 // 1..3 (ultrawide layouts only support 1)
    int aspectMode = 0;                  // AspectMode
    float distanceM = 2.5f;              // 1.5..9
    float size = 1.0f;                   // 1..3.5
    float curvatureDeg = 0.0f;           // 0..180
    float gapM = 0.1f;                   // 0..0.3
    float yawSensitivity = 1.0f;         // 0..3 (left/right turn)
    float pitchSensitivity = 1.0f;       // 0..3 (nod)
    float rollSensitivity = 1.0f;        // 0..3 (head tilt)
    float stabilization = 0.30f;          // 0..1; extra temporal smoothing for the view

    // Global hotkeys for recenter, projection toggle and drift calibration.
    // Modifier bits: 1=Alt, 2=Ctrl, 4=Shift, 8=Win. A virtual key of 0 disables
    // the shortcut.
    std::array<int, 3> hotkeyMods{3, 3, 3};
    std::array<int, 3> hotkeyKeys{'R', 'S', 'D'};
    bool floatingTopmost = true;

    // Sidebar group expand/collapse state: session, hotkeys, layout, head
    // tracking, sources. Persisted so the interface reopens the same way.
    std::array<bool, 5> groupOpen{true, true, true, true, true};

    bool driftCalibrationValid = false;
    bool driftCompensation = false;
    float driftBiasX = 0.0f;             // rad/s, sensor body axes
    float driftBiasY = 0.0f;
    float driftBiasZ = 0.0f;
    int trackerMode = 0;                 // TrackerMode
    int outputRefreshHz = 0;             // 0 = keep current mode; otherwise request this rate
    float glassesFovDiagonalDeg = 46.0f; // XREAL Air nominal diagonal field of view
    std::wstring targetKey;              // empty = automatic / preview only when no glasses
    std::array<std::wstring, 3> sourceKeys; // empty = automatic per screen
};

AspectMode aspectModeFromSettings(const Settings& s);
float aspectRatio(AspectMode mode);
const wchar_t* aspectDisplayName(AspectMode mode);

// Portable settings file next to NebulaOpen.exe. This is the only settings
// location read or written by the application.
std::wstring settingsFilePath();
bool loadSettings(Settings& out);
bool saveSettings(const Settings& s);

} // namespace nebula
