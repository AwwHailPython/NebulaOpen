// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <vector>

namespace nebula {
namespace {

std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring fromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

float parseFloat(const std::string& value, float fallback) {
    try {
        size_t used = 0;
        float f = std::stof(value, &used);
        if (used == 0) return fallback;
        return f;
    } catch (...) { return fallback; }
}

int parseInt(const std::string& value, int fallback) {
    try {
        size_t used = 0;
        int v = std::stoi(value, &used);
        if (used == 0) return fallback;
        return v;
    } catch (...) { return fallback; }
}


std::wstring executableDirectory() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), (DWORD)buffer.size());
        if (n == 0) return {};
        if (n < buffer.size()) {
            std::wstring modulePath(buffer.data(), n);
            const size_t slash = modulePath.find_last_of(L"\\/");
            if (slash == std::wstring::npos) return {};
            return modulePath.substr(0, slash);
        }
        if (buffer.size() >= 32768) return {};
        buffer.resize(buffer.size() * 2);
    }
}


bool readSettingsFile(const std::wstring& path, Settings& loaded) {
    std::ifstream f(path.c_str());
    if (!f.is_open()) return false;

    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq));
        const std::string value = trim(line.substr(eq + 1));
        if (key == "screenCount") loaded.screenCount = parseInt(value, loaded.screenCount);
        else if (key == "aspectMode") loaded.aspectMode = parseInt(value, loaded.aspectMode);
        else if (key == "distanceM") loaded.distanceM = parseFloat(value, loaded.distanceM);
        else if (key == "size") loaded.size = parseFloat(value, loaded.size);
        else if (key == "curvatureDeg") loaded.curvatureDeg = parseFloat(value, loaded.curvatureDeg);
        else if (key == "gapM") loaded.gapM = parseFloat(value, loaded.gapM);
        else if (key == "yawSensitivity") loaded.yawSensitivity = parseFloat(value, loaded.yawSensitivity);
        else if (key == "pitchSensitivity") loaded.pitchSensitivity = parseFloat(value, loaded.pitchSensitivity);
        else if (key == "rollSensitivity") loaded.rollSensitivity = parseFloat(value, loaded.rollSensitivity);
        else if (key == "stabilization") loaded.stabilization = parseFloat(value, loaded.stabilization);
        else if (key == "hotkeyMods0") loaded.hotkeyMods[0] = parseInt(value, loaded.hotkeyMods[0]);
        else if (key == "hotkeyMods1") loaded.hotkeyMods[1] = parseInt(value, loaded.hotkeyMods[1]);
        else if (key == "hotkeyMods2") loaded.hotkeyMods[2] = parseInt(value, loaded.hotkeyMods[2]);
        else if (key == "hotkeyKey0") loaded.hotkeyKeys[0] = parseInt(value, loaded.hotkeyKeys[0]);
        else if (key == "hotkeyKey1") loaded.hotkeyKeys[1] = parseInt(value, loaded.hotkeyKeys[1]);
        else if (key == "hotkeyKey2") loaded.hotkeyKeys[2] = parseInt(value, loaded.hotkeyKeys[2]);
        else if (key == "floatingTopmost") loaded.floatingTopmost = parseInt(value, loaded.floatingTopmost ? 1 : 0) != 0;
        else if (key == "groupSessionOpen") loaded.groupOpen[0] = parseInt(value, loaded.groupOpen[0] ? 1 : 0) != 0;
        else if (key == "groupHotkeysOpen") loaded.groupOpen[1] = parseInt(value, loaded.groupOpen[1] ? 1 : 0) != 0;
        else if (key == "groupLayoutOpen") loaded.groupOpen[2] = parseInt(value, loaded.groupOpen[2] ? 1 : 0) != 0;
        else if (key == "groupTrackingOpen") loaded.groupOpen[3] = parseInt(value, loaded.groupOpen[3] ? 1 : 0) != 0;
        else if (key == "groupSourcesOpen") loaded.groupOpen[4] = parseInt(value, loaded.groupOpen[4] ? 1 : 0) != 0;
        else if (key == "driftCalibrationValid") loaded.driftCalibrationValid = parseInt(value, 0) != 0;
        else if (key == "driftCompensation") loaded.driftCompensation = parseInt(value, 0) != 0;
        else if (key == "driftBiasX") loaded.driftBiasX = parseFloat(value, loaded.driftBiasX);
        else if (key == "driftBiasY") loaded.driftBiasY = parseFloat(value, loaded.driftBiasY);
        else if (key == "driftBiasZ") loaded.driftBiasZ = parseFloat(value, loaded.driftBiasZ);
        else if (key == "trackerMode") loaded.trackerMode = parseInt(value, loaded.trackerMode);
        else if (key == "outputRefreshHz") loaded.outputRefreshHz = parseInt(value, loaded.outputRefreshHz);
        else if (key == "glassesFovDiagonalDeg") loaded.glassesFovDiagonalDeg = parseFloat(value, loaded.glassesFovDiagonalDeg);
        else if (key == "targetKey") loaded.targetKey = fromUtf8(value);
        else if (key == "sourceKey0") loaded.sourceKeys[0] = fromUtf8(value);
        else if (key == "sourceKey1") loaded.sourceKeys[1] = fromUtf8(value);
        else if (key == "sourceKey2") loaded.sourceKeys[2] = fromUtf8(value);
    }
    return true;
}

void sanitizeSettings(Settings& loaded) {
    loaded.screenCount = std::max(1, std::min(3, loaded.screenCount));
    loaded.aspectMode = std::max(0, std::min(2, loaded.aspectMode));
    if (loaded.aspectMode != 0) loaded.screenCount = 1;
    loaded.distanceM = std::max(1.5f, std::min(9.0f, loaded.distanceM));
    loaded.size = std::max(1.0f, std::min(3.5f, loaded.size));
    loaded.curvatureDeg = std::max(0.0f, std::min(180.0f, loaded.curvatureDeg));
    loaded.gapM = std::max(0.0f, std::min(0.3f, loaded.gapM));
    loaded.yawSensitivity = std::max(0.0f, std::min(kMaxTrackingSensitivity, loaded.yawSensitivity));
    loaded.pitchSensitivity = std::max(0.0f, std::min(kMaxTrackingSensitivity, loaded.pitchSensitivity));
    loaded.rollSensitivity = std::max(0.0f, std::min(kMaxTrackingSensitivity, loaded.rollSensitivity));
    loaded.stabilization = std::max(0.0f, std::min(1.0f, loaded.stabilization));
    for (int i = 0; i < (int)loaded.hotkeyMods.size(); ++i) {
        loaded.hotkeyMods[(size_t)i] = std::max(0, std::min(15, loaded.hotkeyMods[(size_t)i]));
        if (loaded.hotkeyKeys[(size_t)i] < 0 || loaded.hotkeyKeys[(size_t)i] > 254) loaded.hotkeyKeys[(size_t)i] = 0;
    }
    const bool driftFinite = std::isfinite(loaded.driftBiasX) && std::isfinite(loaded.driftBiasY) &&
                             std::isfinite(loaded.driftBiasZ);
    const float driftMagnitude = std::sqrt(loaded.driftBiasX * loaded.driftBiasX +
                                           loaded.driftBiasY * loaded.driftBiasY +
                                           loaded.driftBiasZ * loaded.driftBiasZ);
    if (!driftFinite || driftMagnitude > kMaxDriftBiasRadPerSec) {
        loaded.driftCalibrationValid = false;
        loaded.driftBiasX = loaded.driftBiasY = loaded.driftBiasZ = 0.0f;
    }
    if (!loaded.driftCalibrationValid) loaded.driftCompensation = false;
    loaded.trackerMode = std::max(0, std::min(2, loaded.trackerMode));
    loaded.outputRefreshHz = std::max(0, std::min(360, loaded.outputRefreshHz));
    loaded.glassesFovDiagonalDeg = std::max(30.0f, std::min(70.0f, loaded.glassesFovDiagonalDeg));
}

bool writeSettingsFile(const std::wstring& path, const Settings& s) {
    const std::wstring temp = path + L".tmp";
    std::ofstream f(temp.c_str(), std::ios::trunc);
    if (!f.is_open()) return false;

    f << "# Nebula Open for Windows settings (portable, next to NebulaOpen.exe)\n";
    f << "# Delete this file to restore defaults.\n";
    f << "screenCount=" << s.screenCount << "\n";
    f << "aspectMode=" << s.aspectMode << "\n";
    f << "distanceM=" << s.distanceM << "\n";
    f << "size=" << s.size << "\n";
    f << "curvatureDeg=" << s.curvatureDeg << "\n";
    f << "gapM=" << s.gapM << "\n";
    f << "yawSensitivity=" << s.yawSensitivity << "\n";
    f << "pitchSensitivity=" << s.pitchSensitivity << "\n";
    f << "rollSensitivity=" << s.rollSensitivity << "\n";
    f << "stabilization=" << s.stabilization << "\n";
    for (int i = 0; i < (int)s.hotkeyMods.size(); ++i) {
        f << "hotkeyMods" << i << "=" << s.hotkeyMods[(size_t)i] << "\n";
    }
    for (int i = 0; i < (int)s.hotkeyKeys.size(); ++i) {
        f << "hotkeyKey" << i << "=" << s.hotkeyKeys[(size_t)i] << "\n";
    }
    f << "floatingTopmost=" << (s.floatingTopmost ? 1 : 0) << "\n";
    f << "groupSessionOpen=" << (s.groupOpen[0] ? 1 : 0) << "\n";
    f << "groupHotkeysOpen=" << (s.groupOpen[1] ? 1 : 0) << "\n";
    f << "groupLayoutOpen=" << (s.groupOpen[2] ? 1 : 0) << "\n";
    f << "groupTrackingOpen=" << (s.groupOpen[3] ? 1 : 0) << "\n";
    f << "groupSourcesOpen=" << (s.groupOpen[4] ? 1 : 0) << "\n";
    f << "driftCalibrationValid=" << (s.driftCalibrationValid ? 1 : 0) << "\n";
    f << "driftCompensation=" << (s.driftCompensation ? 1 : 0) << "\n";
    f << "driftBiasX=" << s.driftBiasX << "\n";
    f << "driftBiasY=" << s.driftBiasY << "\n";
    f << "driftBiasZ=" << s.driftBiasZ << "\n";
    f << "trackerMode=" << s.trackerMode << "\n";
    f << "outputRefreshHz=" << s.outputRefreshHz << "\n";
    f << "glassesFovDiagonalDeg=" << s.glassesFovDiagonalDeg << "\n";
    f << "targetKey=" << toUtf8(s.targetKey) << "\n";
    for (int i = 0; i < 3; ++i) f << "sourceKey" << i << "=" << toUtf8(s.sourceKeys[(size_t)i]) << "\n";

    f.flush();
    const bool flushedOk = f.good();
    f.close();
    if (!flushedOk || f.fail()) {
        DeleteFileW(temp.c_str());
        return false;
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(temp.c_str());
        return false;
    }
    return true;
}

} // namespace

AspectMode aspectModeFromSettings(const Settings& s) {
    return (AspectMode)std::max(0, std::min(2, s.aspectMode));
}

float aspectRatio(AspectMode mode) {
    switch (mode) {
    case AspectMode::Ultrawide21x9: return 21.0f / 9.0f;
    case AspectMode::Ultrawide32x9: return 32.0f / 9.0f;
    case AspectMode::Widescreen16x9:
    default: return 16.0f / 9.0f;
    }
}

const wchar_t* aspectDisplayName(AspectMode mode) {
    switch (mode) {
    case AspectMode::Ultrawide21x9: return L"21:9";
    case AspectMode::Ultrawide32x9: return L"32:9";
    case AspectMode::Widescreen16x9:
    default: return L"16:9";
    }
}

std::wstring settingsFilePath() {
    const std::wstring dir = executableDirectory();
    return dir.empty() ? L"settings.ini" : dir + L"\\settings.ini";
}

bool loadSettings(Settings& s) {
    Settings loaded;
    const std::wstring primary = settingsFilePath();
    const DWORD primaryAttributes = GetFileAttributesW(primary.c_str());
    if (primaryAttributes == INVALID_FILE_ATTRIBUTES || (primaryAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        return false;
    }
    if (!readSettingsFile(primary, loaded)) return false;
    sanitizeSettings(loaded);
    s = loaded;
    return true;
}

bool saveSettings(const Settings& s) {
    return writeSettingsFile(settingsFilePath(), s);
}

} // namespace nebula
