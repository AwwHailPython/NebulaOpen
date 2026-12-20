// SPDX-License-Identifier: GPL-3.0-or-later
#include "tracker.h"
#include <cstdio>
#include <chrono>
#include <thread>
int main() {
    nebula::AirSensor sensor;
    std::wstring error;
    const bool probed = sensor.probe(&error);
    std::wprintf(L"probe=%d error=%ls\n", (int)probed, error.c_str());
    if (!probed) return 1;
    std::wprintf(L"hidPresent=%d\n", (int)sensor.isHidPresent());
    if (!sensor.isHidPresent()) return 2;
    if (!sensor.start(&error)) {
        std::wprintf(L"start failed: %ls\n", error.c_str());
        return 3;
    }
    for (int i = 0; i < 70; ++i) {
        nebula::SensorFrame f = sensor.read();
        std::wprintf(L"t=%d valid=%d quat=(%.4f %.4f %.4f %.4f) yaw=%.2f pitch=%.2f roll=%.2f\n",
                     i, (int)f.valid, f.quat.w, f.quat.x, f.quat.y, f.quat.z, f.yawDeg, f.pitchDeg, f.rollDeg);
        if (i == 0) std::this_thread::sleep_for(std::chrono::seconds(2));
        else std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return 0;
}

