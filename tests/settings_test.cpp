#include "settings.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace nebula;

namespace {

std::wstring executableDirectory() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), (DWORD)buffer.size());
        if (n == 0) return {};
        if (n < buffer.size()) {
            std::wstring path(buffer.data(), n);
            const size_t slash = path.find_last_of(L"\\/");
            if (slash == std::wstring::npos) return {};
            return path.substr(0, slash);
        }
        if (buffer.size() >= 32768) return {};
        buffer.resize(buffer.size() * 2);
    }
}

bool nearValue(float a, float b) {
    return std::fabs(a - b) <= 1e-6f * std::max(1.0f, std::fabs(a));
}

} // namespace

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            std::printf("FAIL: %s\n", what);
            ++failures;
        }
    };

    const std::wstring dir = executableDirectory();
    const std::wstring expectedPath = dir + L"\\settings.ini";
    check(!dir.empty(), "executable directory is known");
    check(settingsFilePath() == expectedPath, "settingsFilePath is next to the executable");
    std::wprintf(L"settings path: %ls\n", settingsFilePath().c_str());

    DeleteFileW(expectedPath.c_str());
    DeleteFileW((expectedPath + L".tmp").c_str());

    Settings src;
    src.screenCount = 2;
    src.aspectMode = 0;
    src.distanceM = 3.25f;
    src.size = 1.75f;
    src.curvatureDeg = 42.0f;
    src.gapM = 0.2f;
    src.yawSensitivity = 2.2f;
    src.pitchSensitivity = 0.8f;
    src.rollSensitivity = 1.6f;
    src.stabilization = 0.65f;
    src.hotkeyMods = {1, 2, 4};
    src.hotkeyKeys = {'A', 'B', 'C'};
    src.floatingTopmost = false;
    src.groupOpen = {false, true, false, true, false};
    src.driftCalibrationValid = true;
    src.driftCompensation = true;
    src.driftBiasX = 0.011f;
    src.driftBiasY = -0.022f;
    src.driftBiasZ = 0.033f;
    src.trackerMode = 2;
    src.outputRefreshHz = 90;
    src.glassesFovDiagonalDeg = 52.0f;
    src.targetKey = L"\\\\.\\DISPLAY5|Air 2 Ultra";
    src.sourceKeys = {L"\\\\.\\DISPLAY48|VDD by MTT", L"\\\\.\\DISPLAY49|VDD by MTT", L"__pattern__"};

    const bool saved = saveSettings(src);
    check(saved, "saveSettings succeeded");
    if (saved) {
        check(GetFileAttributesW(expectedPath.c_str()) != INVALID_FILE_ATTRIBUTES,
              "settings.ini exists next to the executable");

        std::ifstream file(expectedPath.c_str());
        const std::string contents((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const std::vector<std::string> keys = {
            "screenCount", "aspectMode", "distanceM", "size", "curvatureDeg", "gapM",
            "yawSensitivity", "pitchSensitivity", "rollSensitivity", "stabilization",
            "hotkeyMods0", "hotkeyMods1", "hotkeyMods2", "hotkeyKey0", "hotkeyKey1", "hotkeyKey2",
            "floatingTopmost", "groupSessionOpen", "groupHotkeysOpen", "groupLayoutOpen",
            "groupTrackingOpen", "groupSourcesOpen", "driftCalibrationValid", "driftCompensation",
            "driftBiasX", "driftBiasY", "driftBiasZ", "trackerMode", "outputRefreshHz",
            "glassesFovDiagonalDeg", "targetKey", "sourceKey0", "sourceKey1", "sourceKey2"};
        for (const auto& key : keys) {
            const bool present = contents.find(key + "=") != std::string::npos;
            if (!present) {
                std::printf("FAIL: missing settings key %s\n", key.c_str());
                ++failures;
            }
        }

        Settings out;
        check(loadSettings(out), "loadSettings succeeded");
        check(out.screenCount == 2, "screenCount round-trip");
        check(out.aspectMode == 0, "aspectMode round-trip");
        check(nearValue(out.distanceM, 3.25f), "distanceM round-trip");
        check(nearValue(out.size, 1.75f), "size round-trip");
        check(nearValue(out.curvatureDeg, 42.0f), "curvatureDeg round-trip");
        check(nearValue(out.gapM, 0.2f), "gapM round-trip");
        check(nearValue(out.yawSensitivity, 2.2f), "yawSensitivity round-trip");
        check(nearValue(out.pitchSensitivity, 0.8f), "pitchSensitivity round-trip");
        check(nearValue(out.rollSensitivity, 1.6f), "rollSensitivity round-trip");
        check(nearValue(out.stabilization, 0.65f), "stabilization round-trip");
        check(out.hotkeyMods == src.hotkeyMods, "hotkeyMods round-trip");
        check(out.hotkeyKeys == src.hotkeyKeys, "hotkeyKeys round-trip");
        check(out.floatingTopmost == false, "floatingTopmost round-trip");
        check(out.groupOpen == src.groupOpen, "sidebar group open state round-trip");
        check(out.driftCalibrationValid == true, "driftCalibrationValid round-trip");
        check(out.driftCompensation == true, "driftCompensation round-trip");
        check(nearValue(out.driftBiasX, 0.011f), "driftBiasX round-trip");
        check(nearValue(out.driftBiasY, -0.022f), "driftBiasY round-trip");
        check(nearValue(out.driftBiasZ, 0.033f), "driftBiasZ round-trip");
        check(out.trackerMode == 2, "trackerMode round-trip");
        check(out.outputRefreshHz == 90, "outputRefreshHz round-trip");
        check(nearValue(out.glassesFovDiagonalDeg, 52.0f), "glassesFovDiagonalDeg round-trip");
        check(out.targetKey == src.targetKey, "targetKey round-trip");
        check(out.sourceKeys == src.sourceKeys, "sourceKeys round-trip");
    }

    DeleteFileW(expectedPath.c_str());
    DeleteFileW((expectedPath + L".tmp").c_str());
    if (failures == 0) {
        std::printf("settings_test: all fields persisted next to the executable\n");
        return 0;
    }
    std::printf("settings_test: %d failure(s)\n", failures);
    return 1;
}
