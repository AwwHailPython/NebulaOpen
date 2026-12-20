// SPDX-License-Identifier: GPL-3.0-or-later
#include "monitor.h"

#include <algorithm>
#include <cwctype>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace nebula {

using Microsoft::WRL::ComPtr;

namespace {

bool containsNoCase(const std::wstring& haystack, const wchar_t* needle) {
    if (!needle || !*needle) return false;
    std::wstring lower = haystack;
    for (auto& c : lower) c = (wchar_t)std::towlower(c);
    std::wstring n = needle;
    for (auto& c : n) c = (wchar_t)std::towlower(c);
    return lower.find(n) != std::wstring::npos;
}

bool isVirtualDisplayName(const std::wstring& friendly, const std::wstring& adapter) {
    static const wchar_t* kNames[] = {
        L"virtual", L"vdd", L"idd", L"mtt", L"parsec", L"spacedesk", L"basic render",
        L"remote", L"dummy", L"meta", L"sunshine", L"usbmmidd", L"indirect display"
    };
    for (const wchar_t* n : kNames) {
        if (containsNoCase(friendly, n) || containsNoCase(adapter, n)) return true;
    }
    return false;
}

std::wstring queryDisplayConfigName(const std::wstring& gdiName) {
    UINT32 pathCount = 0, modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) return {};
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS) return {};
    for (UINT32 i = 0; i < pathCount; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME sourceName{};
        sourceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        sourceName.header.size = sizeof(sourceName);
        sourceName.header.adapterId = paths[i].sourceInfo.adapterId;
        sourceName.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&sourceName.header) != ERROR_SUCCESS) continue;
        if (gdiName != sourceName.viewGdiDeviceName) continue;
        DISPLAYCONFIG_TARGET_DEVICE_NAME targetName{};
        targetName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        targetName.header.size = sizeof(targetName);
        targetName.header.adapterId = paths[i].targetInfo.adapterId;
        targetName.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&targetName.header) != ERROR_SUCCESS) continue;
        return targetName.monitorFriendlyDeviceName;
    }
    return {};
}

bool isGlassesDisplayName(const std::wstring& friendly, const std::wstring& adapter) {
    static const wchar_t* kNames[] = {
        L"xreal", L"nreal", L"air 2", L"air2", L"nreal air", L"viture", L"rokid", L"rayneo"
    };
    for (const wchar_t* n : kNames) {
        if (containsNoCase(friendly, n) || containsNoCase(adapter, n)) return true;
    }
    return false;
}

} // namespace

std::wstring MonitorInfo::label() const {
    std::wstring s = deviceName.empty() ? L"Display" : deviceName;
    if (!friendlyName.empty()) s += L" - " + friendlyName;
    s += L" (" + std::to_wstring(width) + L"x" + std::to_wstring(height);
    if (refreshHz > 0) s += L" @" + std::to_wstring(refreshHz) + L"Hz";
    s += L")";
    if (primary) s += L" [primary]";
    if (isVirtual) s += L" [virtual]";
    if (isGlasses) s += L" [glasses]";
    return s;
}

std::vector<MonitorInfo> enumerateMonitors(std::wstring* error) {
    std::vector<MonitorInfo> result;
    ComPtr<IDXGIFactory1> factory;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        if (error) *error = L"CreateDXGIFactory1 failed";
        return result;
    }

    for (UINT adapterIndex = 0;; ++adapterIndex) {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(adapterIndex, &adapter))) break;
        DXGI_ADAPTER_DESC1 adapterDesc{};
        adapter->GetDesc1(&adapterDesc);
        std::wstring adapterName = adapterDesc.Description;

        for (UINT outputIndex = 0;; ++outputIndex) {
            ComPtr<IDXGIOutput> output;
            if (FAILED(adapter->EnumOutputs(outputIndex, &output))) break;

            DXGI_OUTPUT_DESC od{};
            if (FAILED(output->GetDesc(&od))) continue;
            if (!od.AttachedToDesktop) continue;

            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(od.Monitor, &mi)) continue;

            MonitorInfo m;
            m.deviceName = od.DeviceName;
            m.adapterName = adapterName;
            m.desktopRect = mi.rcMonitor;
            m.width = mi.rcMonitor.right - mi.rcMonitor.left;
            m.height = mi.rcMonitor.bottom - mi.rcMonitor.top;
            m.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
            m.adapterLuid = adapterDesc.AdapterLuid;
            m.outputIndex = outputIndex;

            DISPLAY_DEVICEW dd{};
            dd.cb = sizeof(dd);
            if (EnumDisplayDevicesW(od.DeviceName, 0, &dd, 0)) {
                m.friendlyName = dd.DeviceString;
            }
            const std::wstring edidName = queryDisplayConfigName(m.deviceName);
            if (!edidName.empty()) m.friendlyName = edidName;
            if (m.friendlyName.empty()) m.friendlyName = adapterName;

            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsW(od.DeviceName, ENUM_CURRENT_SETTINGS, &dm)) {
                m.refreshHz = (int)dm.dmDisplayFrequency;
                if (m.refreshHz <= 1) m.refreshHz = 60;
                DEVMODEW mode{};
                mode.dmSize = sizeof(mode);
                const DWORD currentWidth = dm.dmPelsWidth;
                const DWORD currentHeight = dm.dmPelsHeight;
                for (int mi = 0; EnumDisplaySettingsW(od.DeviceName, mi, &mode); ++mi) {
                    if (mode.dmBitsPerPel != 32 || mode.dmPelsWidth != currentWidth || mode.dmPelsHeight != currentHeight) continue;
                    if (mode.dmDisplayFrequency <= 1) continue;
                    m.refreshRates.push_back((int)mode.dmDisplayFrequency);
                }
                std::sort(m.refreshRates.begin(), m.refreshRates.end());
                m.refreshRates.erase(std::unique(m.refreshRates.begin(), m.refreshRates.end()), m.refreshRates.end());
                if (m.refreshRates.empty()) m.refreshRates.push_back(m.refreshHz);
            }

            m.isVirtual = isVirtualDisplayName(m.friendlyName, m.adapterName);
            m.isGlasses = isGlassesDisplayName(m.friendlyName, m.adapterName);
            if (m.isVirtual) m.isGlasses = false;
            result.push_back(std::move(m));
        }
    }

    std::sort(result.begin(), result.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        if (a.desktopRect.left != b.desktopRect.left) return a.desktopRect.left < b.desktopRect.left;
        if (a.desktopRect.top != b.desktopRect.top) return a.desktopRect.top < b.desktopRect.top;
        return a.deviceName < b.deviceName;
    });
    for (size_t i = 0; i < result.size(); ++i) result[i].index = (int)i;
    return result;
}

const MonitorInfo* findMonitorByKey(const std::vector<MonitorInfo>& monitors, const std::wstring& key) {
    if (key.empty()) return nullptr;
    for (const auto& m : monitors) {
        if (m.key() == key) return &m;
    }
    return nullptr;
}

} // namespace nebula
