// SPDX-License-Identifier: GPL-3.0-or-later
#include "pattern.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

namespace nebula {
namespace {

struct Color {
    BYTE r, g, b;
};

Color mix(Color a, Color b, float t) {
    t = std::max(0.0f, std::min(1.0f, t));
    return {(BYTE)(a.r + (b.r - a.r) * t), (BYTE)(a.g + (b.g - a.g) * t), (BYTE)(a.b + (b.b - a.b) * t)};
}

COLORREF cref(Color c) { return RGB(c.r, c.g, c.b); }

void fillRect(HDC dc, int x, int y, int w, int h, Color c) {
    RECT r{x, y, x + w, y + h};
    HBRUSH b = CreateSolidBrush(cref(c));
    FillRect(dc, &r, b);
    DeleteObject(b);
}

void frameRect(HDC dc, int x, int y, int w, int h, Color c, int thickness = 1) {
    HPEN p = CreatePen(PS_SOLID, thickness, cref(c));
    HGDIOBJ old = SelectObject(dc, p);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, x, y, x + w, y + h);
    SelectObject(dc, oldBrush);
    SelectObject(dc, old);
    DeleteObject(p);
}

void roundedPanel(HDC dc, int x, int y, int w, int h, int radius, Color fill, Color border) {
    HBRUSH brush = CreateSolidBrush(cref(fill));
    HPEN pen = CreatePen(PS_SOLID, 2, cref(border));
    HGDIOBJ ob = SelectObject(dc, brush);
    HGDIOBJ op = SelectObject(dc, pen);
    RoundRect(dc, x, y, x + w, y + h, radius, radius);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
    DeleteObject(brush);
}

HFONT makeFont(int px, int weight = FW_NORMAL) {
    return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

void text(HDC dc, int x, int y, int w, int h, const wchar_t* s, Color c, HFONT font, UINT flags = DT_LEFT | DT_TOP | DT_SINGLELINE) {
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, cref(c));
    RECT r{x, y, x + w, y + h};
    DrawTextW(dc, s, -1, &r, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

void drawGrid(HDC dc, int width, int height, Color c) {
    HPEN pen = CreatePen(PS_SOLID, 1, cref(c));
    HGDIOBJ old = SelectObject(dc, pen);
    const int step = std::max(48, height / 16);
    for (int x = 0; x < width; x += step) {
        MoveToEx(dc, x, 0, nullptr);
        LineTo(dc, x, height);
    }
    for (int y = 0; y < height; y += step) {
        MoveToEx(dc, 0, y, nullptr);
        LineTo(dc, width, y);
    }
    SelectObject(dc, old);
    DeleteObject(pen);
}

} // namespace

bool createTestPatternTexture(ID3D11Device* device, int displayIndex, AspectMode aspect, bool hasMonitorSource,
                              StaticTexture& out, std::wstring* error) {
    float ratio = aspectRatio(aspect);
    int width = 1920;
    int height = 1080;
    if (aspect == AspectMode::Ultrawide21x9) width = 2520;
    else if (aspect == AspectMode::Ultrawide32x9) width = 3840;

    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        if (error) *error = L"CreateDIBSection failed while drawing a test pattern";
        return false;
    }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);

    const float h = (float)height;
    const auto px = [&](float v) { return (int)(v * h); };
    Color accent = {64, 220, 235};
    if (displayIndex == 1) accent = {166, 132, 255};
    else if (displayIndex == 2) accent = {255, 174, 92};
    if (!hasMonitorSource) accent = {255, 104, 118};

    // Deep gradient background.
    for (int i = 0; i < 48; ++i) {
        Color top{9, 14, 25};
        Color bottom{19, 31, 52};
        Color c = mix(top, bottom, (float)i / 47.0f);
        fillRect(dc, 0, (int)(i * height / 48.0f), width, (int)(height / 48.0f) + 1, c);
    }
    drawGrid(dc, width, height, {30, 43, 65});

    // Header bar.
    fillRect(dc, 0, 0, width, px(0.105f), {12, 18, 30});
    fillRect(dc, 0, px(0.105f) - 1, width, 2, mix(accent, {10, 15, 25}, 0.55f));
    fillRect(dc, px(0.06f), px(0.045f), px(0.018f), px(0.018f), accent);
    HFONT fontHeader = makeFont(px(0.023f), FW_SEMIBOLD);
    HFONT fontBody = makeFont(px(0.028f));
    HFONT fontSmall = makeFont(px(0.019f), FW_SEMIBOLD);
    HFONT fontBig = makeFont(px(0.125f), FW_BOLD);

    text(dc, px(0.092f), px(0.035f), px(0.6f), px(0.05f), L"NEBULA  //  VIRTUAL DESKTOP", {206, 220, 239}, fontHeader);
    wchar_t buf[128]{};
    swprintf(buf, 128, L"DISPLAY %d", displayIndex + 1);
    text(dc, width - px(0.35f), px(0.035f), px(0.30f), px(0.05f), buf, accent, fontHeader, DT_RIGHT | DT_TOP | DT_SINGLELINE);

    // Left marketing/title block.
    wchar_t title[96]{};
    swprintf(title, 96, L"SCREEN %d", displayIndex + 1);
    text(dc, px(0.06f), px(0.145f), px(0.62f), px(0.14f), title, {239, 245, 255}, fontBig);
    const wchar_t* subtitle = hasMonitorSource
        ? L"Live desktop source is connected to this virtual screen."
        : L"No monitor source is assigned. This calibration card is shown instead.";
    text(dc, px(0.065f), px(0.275f), px(0.75f), px(0.07f), subtitle, {154, 172, 197}, fontBody);
    fillRect(dc, px(0.065f), px(0.345f), px(0.16f), 3, accent);

    // Fake desktop window centered on the right side.
    const int winW = px(0.56f);
    const int winH = px(0.40f);
    const int winX = width - winW - px(0.07f);
    const int winY = px(0.145f);
    roundedPanel(dc, winX, winY, winW, winH, px(0.016f), {17, 25, 40}, {43, 60, 86});
    fillRect(dc, winX + 2, winY + 2, winW - 4, px(0.050f), {25, 37, 58});
    for (int i = 0; i < 3; ++i) {
        HBRUSH dot = CreateSolidBrush(cref(i == 0 ? Color{255, 107, 118} : (i == 1 ? Color{255, 193, 94} : Color{99, 220, 147})));
        HGDIOBJ old = SelectObject(dc, dot);
        Ellipse(dc, winX + px(0.022f) + i * px(0.028f), winY + px(0.018f), winX + px(0.040f) + i * px(0.028f), winY + px(0.036f));
        SelectObject(dc, old);
        DeleteObject(dot);
    }
    text(dc, winX + px(0.12f), winY + px(0.010f), px(0.35f), px(0.04f), L"Workspace", {184, 200, 223}, fontSmall);
    const int sidebarW = px(0.14f);
    fillRect(dc, winX + 2, winY + px(0.06f), sidebarW, winH - px(0.06f) - 2, {13, 20, 34});
    fillRect(dc, winX + sidebarW, winY + px(0.06f), 1, winH - px(0.06f) - 2, {36, 51, 75});
    for (int i = 0; i < 5; ++i) {
        const int ly = winY + px(0.10f) + i * px(0.045f);
        fillRect(dc, winX + px(0.032f), ly, px(0.022f), px(0.022f), i == 0 ? accent : Color{70, 94, 128});
        fillRect(dc, winX + px(0.064f), ly + px(0.006f), px(0.062f), px(0.010f), {64, 86, 119});
    }
    // Main fake content.
    text(dc, winX + sidebarW + px(0.035f), winY + px(0.085f), px(0.3f), px(0.04f), L"Virtual display", {224, 236, 251}, fontSmall);
    fillRect(dc, winX + sidebarW + px(0.035f), winY + px(0.13f), winW - sidebarW - px(0.07f), px(0.010f), {49, 68, 97});
    const int cardGap = px(0.02f);
    const int cardW = (winW - sidebarW - px(0.07f) - 2 * cardGap) / 3;
    for (int i = 0; i < 3; ++i) {
        const int cx = winX + sidebarW + px(0.035f) + i * (cardW + cardGap);
        const int cy = winY + px(0.17f);
        roundedPanel(dc, cx, cy, cardW, px(0.13f), px(0.012f), {23, 35, 56}, {38, 57, 85});
        fillRect(dc, cx + px(0.016f), cy + px(0.025f), px(0.035f), px(0.035f), i == 0 ? accent : mix(accent, {60, 80, 110}, 0.45f));
        fillRect(dc, cx + px(0.016f), cy + px(0.080f), (int)(cardW * 0.58f), px(0.009f), {66, 90, 125});
        fillRect(dc, cx + px(0.016f), cy + px(0.100f), (int)(cardW * 0.38f), px(0.008f), {47, 66, 96});
    }
    fillRect(dc, winX + sidebarW + px(0.035f), winY + px(0.33f), winW - sidebarW - px(0.07f), px(0.008f), {31, 48, 73});

    // Bottom status strip.
    fillRect(dc, 0, height - px(0.085f), width, px(0.085f), {10, 15, 25});
    fillRect(dc, 0, height - px(0.085f), width, 1, {33, 50, 75});

    wchar_t res[96]{};
    swprintf(res, 96, L"%d x %d", width, height);
    text(dc, px(0.06f), height - px(0.066f), px(0.30f), px(0.04f), res, {139, 158, 185}, fontSmall);
    text(dc, width - px(0.62f), height - px(0.066f), px(0.56f), px(0.04f),
         hasMonitorSource ? L"SOURCE: LIVE MONITOR" : L"SOURCE: TEST PATTERN", accent, fontSmall,
         DT_RIGHT | DT_TOP | DT_SINGLELINE);

    // A fine corner marker.
    fillRect(dc, width - px(0.06f), px(0.145f), px(0.012f), px(0.012f), accent);
    frameRect(dc, 0, 0, width, height, {25, 37, 58});

    DeleteObject(fontHeader);
    DeleteObject(fontBody);
    DeleteObject(fontSmall);
    DeleteObject(fontBig);

    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)width;
    td.Height = (UINT)height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = device->CreateTexture2D(&td, nullptr, &out.texture);
    if (SUCCEEDED(hr)) {
        D3D11_BOX box{};
        box.left = 0;
        box.top = 0;
        box.front = 0;
        box.right = (UINT)width;
        box.bottom = (UINT)height;
        box.back = 1;
        // The caller owns the render context; use it transiently here.
        ID3D11DeviceContext* ctx = nullptr;
        device->GetImmediateContext(&ctx);
        if (ctx) {
            ctx->UpdateSubresource(out.texture.Get(), 0, &box, bits, width * 4, 0);
            ctx->Release();
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = td.Format;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MipLevels = 1;
        hr = device->CreateShaderResourceView(out.texture.Get(), &sd, &out.srv);
    }
    out.width = width;
    out.height = height;

    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);

    if (FAILED(hr) || !out.srv) {
        if (error) *error = L"Failed to create test pattern GPU texture";
        out.texture.Reset();
        out.srv.Reset();
        return false;
    }
    (void)ratio;
    return true;
}

} // namespace nebula
