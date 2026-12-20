// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "monitor.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <chrono>
#include <string>

namespace nebula {

// Captures a physical or virtual Windows display into a D3D11 shader resource.
// GDI is used on purpose: it works for indirect/virtual displays across GPU
// adapters, needs no duplication object per output, and lets us composite the
// mouse cursor (DXGI Desktop Duplication excludes it from the frame).
class MonitorCapture {
public:
    MonitorCapture() = default;
    ~MonitorCapture();
    MonitorCapture(const MonitorCapture&) = delete;
    MonitorCapture& operator=(const MonitorCapture&) = delete;

    bool init(ID3D11Device* device, ID3D11DeviceContext* context, const MonitorInfo& monitor);
    void shutdown();

    // Copies the current desktop contents into the GPU texture. Captures at most
    // about 60 times per second. Returns true when a fresh frame was uploaded.
    bool update();

    ID3D11ShaderResourceView* srv() const { return srv_.Get(); }
    const MonitorInfo& monitor() const { return monitor_; }
    int width() const { return width_; }
    int height() const { return height_; }
    bool valid() const { return srv_ != nullptr; }
    const std::wstring& error() const { return error_; }

private:
    bool createBitmap();
    void drawCursor();

    MonitorInfo monitor_;
    ID3D11DeviceContext* context_ = nullptr;
    HDC sourceDC_ = nullptr;
    HDC memoryDC_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ oldBitmap_ = nullptr;
    void* bits_ = nullptr;
    int width_ = 0;
    int height_ = 0;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    std::wstring error_;
    std::chrono::steady_clock::time_point lastCapture_{};
    bool hasCaptured_ = false;
};

} // namespace nebula
