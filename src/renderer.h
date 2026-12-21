// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "capture.h"
#include "math.h"
#include "monitor.h"
#include "pattern.h"
#include "settings.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <memory>
#include <string>
#include <vector>

namespace nebula {

struct ScreenSourceSpec {
    enum class Kind { None, Monitor, TestPattern, Black };
    Kind kind = Kind::None;
    MonitorInfo monitor;
};

// Owns the D3D11 device, the virtual-screen renderer and the optional glasses
// swap chain. It renders a 3DoF scene of up to three curved virtual screens.
class Renderer {
public:
    Renderer() = default;
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool init(HWND mainHwnd, std::wstring* error = nullptr);
    void shutdown();
    bool resizeMain(UINT width, UINT height);
    bool presentMain();
    bool ready() const { return device_ != nullptr; }

    ID3D11Device* device() const { return device_.Get(); }
    ID3D11DeviceContext* context() const { return context_.Get(); }
    IDXGISwapChain* mainSwapChain() const { return mainSwapChain_.Get(); }
    ID3D11RenderTargetView* mainRtv() const { return mainRtv_.Get(); }

    // Creates a swap chain for the glasses window. Passing a null monitor
    // disables output rendering.
    bool setTarget(HWND hwnd, const MonitorInfo* monitor, std::wstring* error = nullptr);
    void clearTarget();
    bool targetActive() const { return targetSwapChain_ != nullptr; }
    const MonitorInfo* targetMonitor() const { return targetMonitor_ ? &*targetMonitor_ : nullptr; }
    int targetWidth() const { return targetWidth_; }
    int targetHeight() const { return targetHeight_; }
    bool targetIsSbs() const { return targetIsSbs_; }

    // Updates the source list. Capture objects are recreated only when this is
    // called, so callers should cache and call it when selections change.
    void setSources(const std::vector<ScreenSourceSpec>& specs);
    void updateSources();

    bool renderPreview(int width, int height, const Quat& camera, const Settings& settings);
    bool renderTarget(const Quat& camera, const Settings& settings);
    bool savePreviewBmp(const std::wstring& path, std::wstring* error = nullptr);
    bool saveMainBmp(const std::wstring& path, std::wstring* error = nullptr);

    ID3D11ShaderResourceView* previewSrv() const { return previewSrv_.Get(); }
    int previewWidth() const { return previewWidth_; }
    int previewHeight() const { return previewHeight_; }

    bool screenUsingPattern(int index) const;
    bool screenUsingBlack(int index) const;
    std::wstring screenError(int index) const;
    std::wstring lastError() const { return lastError_; }

private:
    struct SourceSlot {
        ScreenSourceSpec spec;
        std::unique_ptr<MonitorCapture> capture;
        StaticTexture pattern;
        bool hasPattern = false;
        bool usingPattern = true;
        std::wstring error;
    };

    bool createDevice(std::wstring* error);
    bool createShaders(std::wstring* error);
    bool createStates(std::wstring* error);
    bool createGrid();
    bool createBlackTexture();
    bool ensureGeometry(const Settings& settings);
    bool ensurePreview(int width, int height);
    bool ensurePatterns(AspectMode aspect);
    void releaseGeometry();
    void releasePreview();
    void releaseTarget();
    void drawScene(ID3D11RenderTargetView* rtv, int width, int height, const Quat& camera,
                   const Settings& settings, bool preview);
    void drawScreens(const Mat4& viewProj, int screenCount);
    void mapConstants(const Mat4& viewProj);
    bool saveTextureBmp(ID3D11Texture2D* source, const std::wstring& path, std::wstring* error);
    void renderEye(ID3D11RenderTargetView* rtv, int width, int height, int x, int y, int viewW, int viewH,
                   const Quat& camera, const Mat4& proj, const Vec3& eyeOffset, int screenCount);

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGIFactory2> factory_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> mainSwapChain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> mainRtv_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> targetSwapChain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> targetRtv_;
    std::unique_ptr<MonitorInfo> targetMonitor_;
    HWND targetHwnd_ = nullptr;
    int targetWidth_ = 0;
    int targetHeight_ = 0;
    bool targetIsSbs_ = false;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> screenVs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> screenPs_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> gridVs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> gridPs_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> screenLayout_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> gridLayout_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constantBuffer_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> gridVb_;
    UINT gridVertexCount_ = 0;
    StaticTexture blackTexture_;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> previewTexture_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> previewRtv_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> previewSrv_;
    int previewWidth_ = 0;
    int previewHeight_ = 0;

    struct ScreenGpu {
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb;
        Microsoft::WRL::ComPtr<ID3D11Buffer> ib;
        UINT indexCount = 0;
        int texWidth = 0;
        int texHeight = 0;
        float yaw = 0.0f;
        float centerX = 0.0f;
    };
    ScreenGpu screensGpu_[3]{};
    bool geometryValid_ = false;
    int geomScreenCount_ = -1;
    int geomAspect_ = -1;
    float geomDistance_ = -1.0f;
    float geomSize_ = -1.0f;
    float geomCurvature_ = -1.0f;
    float geomGap_ = -1.0f;
    int geomSourceAspect_[3] = {-1, -1, -1};
    bool geometryPreviewParamsValid_ = false;

    SourceSlot slots_[3];
    bool patternValid_[3] = {false, false, false};
    int patternAspect_ = -1;
    int patternSlotsBuilt_ = 0;

    std::wstring lastError_;
};

} // namespace nebula

