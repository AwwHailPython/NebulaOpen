// SPDX-License-Identifier: GPL-3.0-or-later
#include "capture.h"

#include <algorithm>

namespace nebula {

MonitorCapture::~MonitorCapture() { shutdown(); }

void MonitorCapture::shutdown() {
    if (memoryDC_ && oldBitmap_) {
        SelectObject(memoryDC_, oldBitmap_);
        oldBitmap_ = nullptr;
    }
    if (bitmap_) {
        DeleteObject(bitmap_);
        bitmap_ = nullptr;
    }
    if (memoryDC_) {
        DeleteDC(memoryDC_);
        memoryDC_ = nullptr;
    }
    if (sourceDC_) {
        DeleteDC(sourceDC_);
        sourceDC_ = nullptr;
    }
    bits_ = nullptr;
    srv_.Reset();
    texture_.Reset();
    context_ = nullptr;
    width_ = height_ = 0;
    hasCaptured_ = false;
}

bool MonitorCapture::createBitmap() {
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width_;
    bmi.bmiHeader.biHeight = -height_; // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(memoryDC_, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        error_ = L"CreateDIBSection failed";
        return false;
    }
    bitmap_ = bmp;
    bits_ = bits;
    oldBitmap_ = SelectObject(memoryDC_, bitmap_);
    if (!oldBitmap_ || oldBitmap_ == HGDI_ERROR) {
        error_ = L"SelectObject failed";
        return false;
    }
    return true;
}

bool MonitorCapture::init(ID3D11Device* device, ID3D11DeviceContext* context, const MonitorInfo& monitor) {
    shutdown();
    monitor_ = monitor;
    context_ = context;
    width_ = monitor.width;
    height_ = monitor.height;
    if (width_ <= 0 || height_ <= 0) {
        error_ = L"Display has an invalid size";
        return false;
    }

    sourceDC_ = CreateDCW(L"DISPLAY", monitor.deviceName.c_str(), nullptr, nullptr);
    if (!sourceDC_) {
        sourceDC_ = CreateDCW(nullptr, monitor.deviceName.c_str(), nullptr, nullptr);
    }
    if (!sourceDC_) {
        error_ = L"Could not open the display device";
        return false;
    }
    // Use a screen-compatible memory DC, not one created from the per-monitor
    // display DC. On some Windows/GDI configurations (observed with virtual
    // displays), a DIB selected into a DC created from a display DC silently
    // ignores DrawIconEx() after a display BitBlt, which made the mouse cursor
    // disappear from captured screens. DrawIconEx works reliably with a DC
    // compatible with the current screen.
    memoryDC_ = CreateCompatibleDC(nullptr);
    if (!memoryDC_) {
        error_ = L"CreateCompatibleDC failed";
        return false;
    }
    if (!createBitmap()) return false;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)width_;
    td.Height = (UINT)height_;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = device->CreateTexture2D(&td, nullptr, &texture_);
    if (FAILED(hr)) {
        error_ = L"CreateTexture2D failed for the capture surface";
        return false;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = td.Format;
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = 1;
    hr = device->CreateShaderResourceView(texture_.Get(), &sd, &srv_);
    if (FAILED(hr)) {
        error_ = L"CreateShaderResourceView failed for the capture surface";
        return false;
    }
    lastCapture_ = {};
    hasCaptured_ = false;
    error_.clear();
    return true;
}

void MonitorCapture::drawCursor() {
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING)) return;
    if (!PtInRect(&monitor_.desktopRect, ci.ptScreenPos)) return;

    ICONINFO ii{};
    if (!GetIconInfo(ci.hCursor, &ii)) return;
    const int x = ci.ptScreenPos.x - monitor_.desktopRect.left - (int)ii.xHotspot;
    const int y = ci.ptScreenPos.y - monitor_.desktopRect.top - (int)ii.yHotspot;
    DrawIconEx(memoryDC_, x, y, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
}

bool MonitorCapture::update() {
    if (!srv_ || !memoryDC_ || !bits_) return false;
    const auto now = std::chrono::steady_clock::now();
    if (hasCaptured_ && now - lastCapture_ < std::chrono::milliseconds(15)) return false;
    lastCapture_ = now;
    hasCaptured_ = true;

    if (!BitBlt(memoryDC_, 0, 0, width_, height_, sourceDC_, 0, 0, SRCCOPY | CAPTUREBLT)) {
        error_ = L"BitBlt from the display failed";
        return false;
    }
    drawCursor();
    // GDI may still be batching the BitBlt/icon draw calls. Flush before the
    // CPU-side DIB bits are read by UpdateSubresource().
    GdiFlush();
    context_->UpdateSubresource(texture_.Get(), 0, nullptr, bits_, width_ * 4, 0);
    error_.clear();
    return true;
}

} // namespace nebula
