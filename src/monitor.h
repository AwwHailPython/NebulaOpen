// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <windows.h>
#include <string>
#include <vector>

namespace nebula {

struct MonitorInfo {
    int index = 0;
    std::wstring deviceName;    // \\.\DISPLAY1
    std::wstring friendlyName;  // EDID model name, e.g. "XREAL Air"
    std::wstring adapterName;
    RECT desktopRect{};
    int width = 0;
    int height = 0;
    int refreshHz = 0;
    bool primary = false;
    bool isVirtual = false;
    bool isGlasses = false;
    std::vector<int> refreshRates; // supported rates at the current resolution
    LUID adapterLuid{};
    UINT outputIndex = 0;

    std::wstring key() const { return deviceName + L"|" + friendlyName; }
    std::wstring label() const;
};

std::vector<MonitorInfo> enumerateMonitors(std::wstring* error = nullptr);

// Returns the monitor matching a stable key; nullptr when not present.
const MonitorInfo* findMonitorByKey(const std::vector<MonitorInfo>& monitors, const std::wstring& key);

} // namespace nebula
