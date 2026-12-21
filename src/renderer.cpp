// SPDX-License-Identifier: GPL-3.0-or-later
#include "renderer.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <dxgi1_2.h>

namespace nebula {
namespace {

constexpr int kSegments = 64;
constexpr float kBaseScreenHeight = 0.62f; // metres at size = 1x (width grows with aspect ratio)
constexpr float kIpd = 0.064f;
constexpr float kFloorY = -1.6f;
constexpr float kNearZ = 0.05f;
constexpr float kFarZ = 100.0f;
constexpr float kPiF = 3.14159265358979323846f;

struct ScreenVertex {
    float x, y, z;
    float u, v;
};
static_assert(sizeof(ScreenVertex) == 20, "unexpected screen vertex size");

struct GridVertex {
    float x, y, z;
    float r, g, b, a;
};
static_assert(sizeof(GridVertex) == 28, "unexpected grid vertex size");

struct SceneConstants {
    Mat4 viewProj;
};

const char* kSceneShader = R"HLSL(
cbuffer SceneCB : register(b0)
{
    row_major float4x4 gViewProj;
};

struct VSIn
{
    float3 pos : POSITION;
    float2 uv : TEXCOORD0;
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

Texture2D gTex : register(t0);
SamplerState gSampler : register(s0);

VSOut VSMain(VSIn input)
{
    VSOut o;
    o.pos = mul(gViewProj, float4(input.pos, 1.0f));
    o.uv = input.uv;
    return o;
}

float4 PSMain(VSOut input) : SV_Target
{
    float3 c = gTex.Sample(gSampler, input.uv).rgb;
    return float4(c, 1.0f);
}
)HLSL";

const char* kGridShader = R"HLSL(
cbuffer SceneCB : register(b0)
{
    row_major float4x4 gViewProj;
};

struct GridIn
{
    float3 pos : POSITION;
    float4 color : COLOR0;
};

struct GridOut
{
    float4 pos : SV_Position;
    float4 color : COLOR0;
};

GridOut VSGrid(GridIn input)
{
    GridOut o;
    o.pos = mul(gViewProj, float4(input.pos, 1.0f));
    o.color = input.color;
    return o;
}

float4 PSGrid(GridOut input) : SV_Target
{
    return input.color;
}
)HLSL";

std::wstring hresultText(HRESULT hr) {
    wchar_t buf[64]{};
    swprintf(buf, 64, L"HRESULT 0x%08lX", (unsigned long)hr);
    return buf;
}

std::wstring bytesToWide(const char* data, size_t size) {
    if (!data || !size) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, data, (int)size, nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, data, (int)size, w.data(), n);
    return w;
}

float glassesFovX(float diagonalDeg, float aspect) {
    const float tanHalfDiag = std::tan(degToRad(diagonalDeg) * 0.5f);
    const float tanHalfH = tanHalfDiag * aspect / std::sqrt(aspect * aspect + 1.0f);
    return 2.0f * std::atan(tanHalfH);
}

void releaseBuffer(Microsoft::WRL::ComPtr<ID3D11Buffer>& b) { b.Reset(); }

} // namespace

Renderer::~Renderer() { shutdown(); }

bool Renderer::init(HWND mainHwnd, std::wstring* error) {
    shutdown();
    lastError_.clear();

    if (!createDevice(&lastError_)) {
        if (error) *error = lastError_;
        return false;
    }
    if (!createShaders(&lastError_)) {
        if (error) *error = lastError_;
        shutdown();
        return false;
    }
    if (!createStates(&lastError_)) {
        if (error) *error = lastError_;
        shutdown();
        return false;
    }
    if (!createBlackTexture()) {
        if (error) *error = lastError_;
        shutdown();
        return false;
    }
    if (!createGrid()) {
        if (error) *error = lastError_;
        shutdown();
        return false;
    }

    RECT rc{};
    GetClientRect(mainHwnd, &rc);
    UINT w = (UINT)std::max<LONG>(1, rc.right - rc.left);
    UINT h = (UINT)std::max<LONG>(1, rc.bottom - rc.top);

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = w;
    sd.Height = h;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    HRESULT hr = factory_->CreateSwapChainForHwnd(device_.Get(), mainHwnd, &sd, nullptr, nullptr, &mainSwapChain_);
    if (FAILED(hr)) {
        lastError_ = L"Could not create the main swap chain: " + hresultText(hr);
        if (error) *error = lastError_;
        shutdown();
        return false;
    }
    factory_->MakeWindowAssociation(mainHwnd, DXGI_MWA_NO_ALT_ENTER);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer;
    hr = mainSwapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(backBuffer.Get(), nullptr, &mainRtv_);
    if (FAILED(hr)) {
        lastError_ = L"Could not create the main render target: " + hresultText(hr);
        if (error) *error = lastError_;
        shutdown();
        return false;
    }
    return true;
}

void Renderer::shutdown() {
    releaseTarget();
    releasePreview();
    releaseGeometry();
    for (auto& slot : slots_) {
        slot.capture.reset();
        slot.pattern.texture.Reset();
        slot.pattern.srv.Reset();
        slot.pattern.width = slot.pattern.height = 0;
        slot.hasPattern = false;
        slot.usingPattern = true;
        slot.error.clear();
        slot.spec = {};
    }
    patternValid_[0] = patternValid_[1] = patternValid_[2] = false;
    patternAspect_ = -1;
    mainRtv_.Reset();
    mainSwapChain_.Reset();
    gridVb_.Reset();
    gridVertexCount_ = 0;
    blackTexture_ = {};
    constantBuffer_.Reset();
    sampler_.Reset();
    rasterizer_.Reset();
    screenLayout_.Reset();
    gridLayout_.Reset();
    screenVs_.Reset();
    screenPs_.Reset();
    gridVs_.Reset();
    gridPs_.Reset();
    context_.Reset();
    device_.Reset();
    factory_.Reset();
    targetHwnd_ = nullptr;
    geometryValid_ = false;
}

bool Renderer::createDevice(std::wstring* error) {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory1;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory1));
    if (FAILED(hr)) {
        *error = L"CreateDXGIFactory1 failed: " + hresultText(hr);
        return false;
    }
    factory1.As(&factory_);
    if (!factory_) {
        *error = L"IDXGIFactory2 is unavailable (Windows 8 or newer is required).";
        return false;
    }

    Microsoft::WRL::ComPtr<IDXGIAdapter1> bestAdapter;
    SIZE_T bestMemory = 0;
    for (UINT i = 0;; ++i) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory1->EnumAdapters1(i, &adapter))) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) continue;
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if (!bestAdapter || desc.DedicatedVideoMemory > bestMemory) {
            bestAdapter = adapter;
            bestMemory = desc.DedicatedVideoMemory;
        }
    }

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL level{};
    if (bestAdapter) {
        hr = D3D11CreateDevice(bestAdapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, 3,
                               D3D11_SDK_VERSION, &device_, &level, &context_);
    } else {
        hr = E_FAIL;
    }
    if (FAILED(hr)) {
        // Fall back to the default hardware adapter, then WARP. This keeps the
        // UI and simulator usable in remote sessions and VMs.
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 3,
                               D3D11_SDK_VERSION, &device_, &level, &context_);
    }
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 3,
                               D3D11_SDK_VERSION, &device_, &level, &context_);
    }
    if (FAILED(hr)) {
        *error = L"D3D11CreateDevice failed: " + hresultText(hr);
        return false;
    }
    return true;
}

bool Renderer::createShaders(std::wstring* error) {
    auto compile = [&](const char* source, const char* entry, const char* target,
                       Microsoft::WRL::ComPtr<ID3DBlob>& blob) -> bool {
        Microsoft::WRL::ComPtr<ID3DBlob> errors;
        HRESULT hr = D3DCompile(source, std::strlen(source), "nebula.hlsl", nullptr, nullptr,
                                entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0, &blob, &errors);
        if (FAILED(hr)) {
            std::wstring msg = L"Shader compilation failed";
            if (errors) msg += L": " + bytesToWide((const char*)errors->GetBufferPointer(), errors->GetBufferSize());
            *error = msg;
            return false;
        }
        return true;
    };

    Microsoft::WRL::ComPtr<ID3DBlob> vsBlob, psBlob, gvsBlob, gpsBlob;
    if (!compile(kSceneShader, "VSMain", "vs_5_0", vsBlob)) return false;
    if (!compile(kSceneShader, "PSMain", "ps_5_0", psBlob)) return false;
    if (!compile(kGridShader, "VSGrid", "vs_5_0", gvsBlob)) return false;
    if (!compile(kGridShader, "PSGrid", "ps_5_0", gpsBlob)) return false;

    HRESULT hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &screenVs_);
    if (SUCCEEDED(hr)) hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &screenPs_);
    if (SUCCEEDED(hr)) hr = device_->CreateVertexShader(gvsBlob->GetBufferPointer(), gvsBlob->GetBufferSize(), nullptr, &gridVs_);
    if (SUCCEEDED(hr)) hr = device_->CreatePixelShader(gpsBlob->GetBufferPointer(), gpsBlob->GetBufferSize(), nullptr, &gridPs_);
    if (FAILED(hr)) {
        *error = L"Create*Shader failed: " + hresultText(hr);
        return false;
    }

    const D3D11_INPUT_ELEMENT_DESC screenElements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    const D3D11_INPUT_ELEMENT_DESC gridElements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    hr = device_->CreateInputLayout(screenElements, 2, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &screenLayout_);
    if (SUCCEEDED(hr)) hr = device_->CreateInputLayout(gridElements, 2, gvsBlob->GetBufferPointer(), gvsBlob->GetBufferSize(), &gridLayout_);
    if (FAILED(hr)) {
        *error = L"CreateInputLayout failed: " + hresultText(hr);
        return false;
    }

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(SceneConstants);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device_->CreateBuffer(&cbd, nullptr, &constantBuffer_);
    if (FAILED(hr)) {
        *error = L"CreateBuffer (constant buffer) failed: " + hresultText(hr);
        return false;
    }
    return true;
}

bool Renderer::createStates(std::wstring* error) {
    D3D11_SAMPLER_DESC samp{};
    samp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samp.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.ComparisonFunc = D3D11_COMPARISON_NEVER;
    samp.MaxLOD = D3D11_FLOAT32_MAX;
    HRESULT hr = device_->CreateSamplerState(&samp, &sampler_);
    if (FAILED(hr)) {
        *error = L"CreateSamplerState failed: " + hresultText(hr);
        return false;
    }
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    rs.FrontCounterClockwise = FALSE;
    rs.DepthClipEnable = TRUE;
    rs.ScissorEnable = FALSE;
    rs.MultisampleEnable = FALSE;
    rs.AntialiasedLineEnable = FALSE;
    hr = device_->CreateRasterizerState(&rs, &rasterizer_);
    if (FAILED(hr)) {
        *error = L"CreateRasterizerState failed: " + hresultText(hr);
        return false;
    }
    return true;
}

bool Renderer::createBlackTexture() {
    blackTexture_ = {};
    const UINT32 black = 0;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = 1;
    td.Height = 1;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = &black;
    init.SysMemPitch = sizeof(UINT32);
    init.SysMemSlicePitch = sizeof(UINT32);
    HRESULT hr = device_->CreateTexture2D(&td, &init, &blackTexture_.texture);
    if (FAILED(hr)) {
        lastError_ = L"Could not create the black screen texture: " + hresultText(hr);
        return false;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = td.Format;
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = 1;
    hr = device_->CreateShaderResourceView(blackTexture_.texture.Get(), &sd, &blackTexture_.srv);
    if (FAILED(hr)) {
        lastError_ = L"Could not create the black screen view: " + hresultText(hr);
        blackTexture_ = {};
        return false;
    }
    blackTexture_.width = 1;
    blackTexture_.height = 1;
    return true;
}

bool Renderer::createGrid() {
    std::vector<GridVertex> verts;
    auto push = [&](float x, float z, float r, float g, float b) {
        verts.push_back({x, kFloorY, z, r, g, b, 1.0f});
    };
    const float extentX = 8.0f;
    const float zNear = 1.0f;
    const float zFar = -16.0f;
    auto fade = [](float z) {
        float t = std::max(0.0f, std::min(1.0f, (z - (-16.0f)) / 17.0f)); // 0 far, 1 near
        return 0.06f + t * 0.12f;
    };
    for (int ix = -16; ix <= 16; ++ix) {
        const float x = ix * 0.5f;
        const float bright = (ix == 0) ? 1.7f : 1.0f;
        push(x, zNear, 0.12f * bright, 0.17f * bright, 0.25f * bright);
        push(x, zFar, 0.035f, 0.055f, 0.085f);
    }
    for (int iz = -32; iz <= 2; ++iz) {
        const float z = iz * 0.5f;
        const float c = fade(z);
        push(-extentX, z, c * 0.85f, c * 1.15f, c * 1.6f);
        push(extentX, z, c * 0.85f, c * 1.15f, c * 1.6f);
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = (UINT)(verts.size() * sizeof(GridVertex));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = verts.data();
    HRESULT hr = device_->CreateBuffer(&bd, &init, &gridVb_);
    if (FAILED(hr)) {
        lastError_ = L"Could not create the preview grid: " + hresultText(hr);
        return false;
    }
    gridVertexCount_ = (UINT)verts.size();
    return true;
}

void Renderer::releasePreview() {
    previewSrv_.Reset();
    previewRtv_.Reset();
    previewTexture_.Reset();
    previewWidth_ = previewHeight_ = 0;
}

bool Renderer::ensurePreview(int width, int height) {
    width = std::max(16, width);
    height = std::max(16, height);
    if (previewTexture_ && previewWidth_ == width && previewHeight_ == height) return true;
    releasePreview();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)width;
    td.Height = (UINT)height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = device_->CreateTexture2D(&td, nullptr, &previewTexture_);
    if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(previewTexture_.Get(), nullptr, &previewRtv_);
    if (SUCCEEDED(hr)) {
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = td.Format;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MipLevels = 1;
        hr = device_->CreateShaderResourceView(previewTexture_.Get(), &sd, &previewSrv_);
    }
    if (FAILED(hr)) {
        lastError_ = L"Preview render target creation failed: " + hresultText(hr);
        releasePreview();
        return false;
    }
    previewWidth_ = width;
    previewHeight_ = height;
    return true;
}

bool Renderer::resizeMain(UINT width, UINT height) {
    if (!mainSwapChain_) return false;
    width = std::max(1u, width);
    height = std::max(1u, height);
    mainRtv_.Reset();
    HRESULT hr = mainSwapChain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        lastError_ = L"ResizeBuffers failed: " + hresultText(hr);
        return false;
    }
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer;
    hr = mainSwapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(backBuffer.Get(), nullptr, &mainRtv_);
    if (FAILED(hr)) {
        lastError_ = L"Main render target recreation failed: " + hresultText(hr);
        return false;
    }
    return true;
}

bool Renderer::presentMain() {
    if (!mainSwapChain_) return false;
    HRESULT hr = mainSwapChain_->Present(1, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        lastError_ = L"The D3D11 device was removed. Restart the application.";
        return false;
    }
    return true;
}

bool Renderer::setTarget(HWND hwnd, const MonitorInfo* monitor, std::wstring* error) {
    releaseTarget();
    targetHwnd_ = hwnd;
    if (!monitor || !hwnd) {
        return true;
    }
    targetMonitor_ = std::make_unique<MonitorInfo>(*monitor);
    targetWidth_ = monitor->width;
    targetHeight_ = monitor->height;
    targetIsSbs_ = targetWidth_ > (int)(targetHeight_ * 2.5f);

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = (UINT)targetWidth_;
    sd.Height = (UINT)targetHeight_;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    HRESULT hr = factory_->CreateSwapChainForHwnd(device_.Get(), hwnd, &sd, nullptr, nullptr, &targetSwapChain_);
    if (FAILED(hr)) {
        lastError_ = L"Could not create the glasses swap chain: " + hresultText(hr);
        if (error) *error = lastError_;
        releaseTarget();
        return false;
    }
    factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer;
    hr = targetSwapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(backBuffer.Get(), nullptr, &targetRtv_);
    if (FAILED(hr)) {
        lastError_ = L"Could not create the glasses render target: " + hresultText(hr);
        if (error) *error = lastError_;
        releaseTarget();
        return false;
    }
    return true;
}

void Renderer::releaseTarget() {
    targetRtv_.Reset();
    targetSwapChain_.Reset();
    targetMonitor_.reset();
    targetWidth_ = targetHeight_ = 0;
    targetIsSbs_ = false;
}

void Renderer::clearTarget() {
    releaseTarget();
    targetHwnd_ = nullptr;
}

void Renderer::setSources(const std::vector<ScreenSourceSpec>& specs) {
    for (int i = 0; i < 3; ++i) {
        slots_[i].capture.reset();
        slots_[i].error.clear();
        slots_[i].spec = {};
        slots_[i].spec.kind = ScreenSourceSpec::Kind::None;
        slots_[i].usingPattern = true;
    }
    for (int i = 0; i < 3 && i < (int)specs.size(); ++i) {
        slots_[i].spec = specs[(size_t)i];
        if (slots_[i].spec.kind == ScreenSourceSpec::Kind::Monitor) {
            auto cap = std::make_unique<MonitorCapture>();
            std::wstring err;
            if (cap->init(device_.Get(), context_.Get(), slots_[i].spec.monitor)) {
                slots_[i].capture = std::move(cap);
                slots_[i].usingPattern = false;
            } else {
                slots_[i].error = cap->error();
                slots_[i].usingPattern = true;
            }
        } else if (slots_[i].spec.kind == ScreenSourceSpec::Kind::Black) {
            slots_[i].usingPattern = false;
        } else {
            slots_[i].usingPattern = true;
        }
    }
    geometryValid_ = false;
}

void Renderer::updateSources() {
    for (auto& slot : slots_) {
        if (slot.capture) {
            if (slot.capture->update()) {
                // success
            } else if (!slot.capture->error().empty()) {
                slot.error = slot.capture->error();
            }
        }
    }
}

bool Renderer::ensurePatterns(AspectMode aspect) {
    if (patternAspect_ != (int)aspect) {
        for (int i = 0; i < 3; ++i) {
            slots_[i].pattern.texture.Reset();
            slots_[i].pattern.srv.Reset();
            slots_[i].pattern.width = slots_[i].pattern.height = 0;
            patternValid_[i] = false;
        }
        patternAspect_ = (int)aspect;
        geometryValid_ = false;
    }
    for (int i = 0; i < 3; ++i) {
        if (!slots_[i].usingPattern) continue;
        if (patternValid_[i]) continue;
        StaticTexture tex;
        std::wstring err;
        if (createTestPatternTexture(device_.Get(), i, aspect, false, tex, &err)) {
            slots_[i].pattern = std::move(tex);
            patternValid_[i] = true;
        } else {
            slots_[i].error = err;
        }
    }
    return true;
}

void Renderer::releaseGeometry() {
    for (auto& s : screensGpu_) {
        s.vb.Reset();
        s.ib.Reset();
        s.indexCount = 0;
        s.texWidth = s.texHeight = 0;
        s.yaw = s.centerX = 0.0f;
    }
    geometryValid_ = false;
}

bool Renderer::ensureGeometry(const Settings& settings) {
    const AspectMode aspect = aspectModeFromSettings(settings);
    ensurePatterns(aspect);

    const int count = settings.aspectMode == 0 ? std::max(1, std::min(3, settings.screenCount)) : 1;
    const float distance = std::max(1.5f, std::min(9.0f, settings.distanceM));
    const float size = std::max(1.0f, std::min(3.5f, settings.size));
    const float gap = std::max(0.0f, std::min(0.3f, settings.gapM));
    const float curvature = std::max(0.0f, std::min(180.0f, settings.curvatureDeg));

    int sourceAspectKey[3] = {-1, -1, -1};
    for (int i = 0; i < 3; ++i) {
        int tw = 0, th = 0;
        if (i < count && slots_[i].spec.kind != ScreenSourceSpec::Kind::Black) {
            if (!slots_[i].usingPattern && slots_[i].capture) {
                tw = slots_[i].capture->width();
                th = slots_[i].capture->height();
            } else {
                tw = slots_[i].pattern.width;
                th = slots_[i].pattern.height;
            }
        }
        if (tw > 0 && th > 0) sourceAspectKey[i] = (tw << 16) ^ th;
    }

    if (geometryValid_ && geomScreenCount_ == count && geomAspect_ == (int)aspect &&
        std::fabs(geomDistance_ - distance) < 1e-5f && std::fabs(geomSize_ - size) < 1e-5f &&
        std::fabs(geomCurvature_ - curvature) < 1e-4f && std::fabs(geomGap_ - gap) < 1e-5f &&
        geomSourceAspect_[0] == sourceAspectKey[0] && geomSourceAspect_[1] == sourceAspectKey[1] &&
        geomSourceAspect_[2] == sourceAspectKey[2]) {
        return true;
    }

    releaseGeometry();

    const float a = aspectRatio(aspect);
    const float h = kBaseScreenHeight * size;
    const float w = h * a;
    const float theta = degToRad(curvature);
    const bool curved = theta > 0.001f;
    float radius = 0.0f;
    float panelTheta = theta;
    float gapAngle = 0.0f;
    if (curved) {
        if (count == 1) {
            radius = (w * 0.5f) / std::sin(theta * 0.5f);
        } else {
            // For multiple screens, curvature is the total arc angle of the
            // whole group. Solve for the shared radius that fits every screen
            // width and gap; each screen then occupies only its portion of the
            // single common arc instead of bending around its own center.
            auto totalArcAtRadius = [&](float r) {
                const float panel = 2.0f * std::asin(std::max(0.0f, std::min(1.0f, w / (2.0f * r))));
                const float gapA = 2.0f * std::asin(std::max(0.0f, std::min(1.0f, gap / (2.0f * r))));
                return (float)count * panel + (float)(count - 1) * gapA;
            };
            float lo = w * 0.5f;
            float hi = std::max(distance, lo + 1.0f);
            for (int guard = 0; guard < 64 && totalArcAtRadius(hi) > theta; ++guard) hi *= 2.0f;
            for (int iter = 0; iter < 64; ++iter) {
                const float mid = (lo + hi) * 0.5f;
                if (totalArcAtRadius(mid) > theta) lo = mid;
                else hi = mid;
            }
            radius = (lo + hi) * 0.5f;
            panelTheta = 2.0f * std::asin(std::max(0.0f, std::min(1.0f, w / (2.0f * radius))));
            gapAngle = 2.0f * std::asin(std::max(0.0f, std::min(1.0f, gap / (2.0f * radius))));
        }
    }
    // Curved layouts use one shared curvature center on the central viewing
    // axis. All screens are segments of that same arc, placed by their arc
    // width and the configured gap; no screen has its own curvature center.
    const float arcCenterZ = -distance + radius;

    for (int i = 0; i < count; ++i) {
        const float slotOffset = (float)i - (float)(count - 1) * 0.5f;
        float centerX = 0.0f;
        float centerZ = -distance;
        float yaw = 0.0f;
        if (curved) {
            const float beta = slotOffset * (panelTheta + gapAngle);
            centerX = radius * std::sin(beta);
            centerZ = arcCenterZ - radius * std::cos(beta);
            yaw = -beta;
        } else {
            centerX = slotOffset * (w + gap);
            // Flat layouts fan the side screens toward the viewer. With the
            // local +Z normal, this keeps them facing a shared head position.
            yaw = count > 1 ? -std::atan2(centerX, distance) : 0.0f;
        }

        int texW = 0, texH = 0;
        if (slots_[i].spec.kind != ScreenSourceSpec::Kind::Black) {
            if (!slots_[i].usingPattern && slots_[i].capture) {
                texW = slots_[i].capture->width();
                texH = slots_[i].capture->height();
            } else {
                texW = slots_[i].pattern.width;
                texH = slots_[i].pattern.height;
            }
        }
        const float contentAspect = (texW > 0 && texH > 0) ? (float)texW / (float)texH : a;
        const float scaleU = std::min(1.0f, contentAspect / a);
        const float scaleV = std::min(1.0f, a / contentAspect);

        std::vector<ScreenVertex> verts;
        verts.reserve((kSegments + 1) * 2);
        std::vector<unsigned int> indices;
        indices.reserve(kSegments * 6);

        for (int c = 0; c <= kSegments; ++c) {
            const float uParam = (float)c / (float)kSegments;
            const float s = uParam - 0.5f;
            float xLocal, zLocal;
            if (curved) {
                const float phi = s * panelTheta;
                xLocal = radius * std::sin(phi);
                zLocal = radius * (1.0f - std::cos(phi));
            } else {
                xLocal = s * w;
                zLocal = 0.0f;
            }
            for (int row = 0; row < 2; ++row) {
                const float t = (float)row;
                const float y = (0.5f - t) * h;
                const float cy = std::cos(yaw), sy = std::sin(yaw);
                const float xRot = xLocal * cy + zLocal * sy;
                const float zRot = -xLocal * sy + zLocal * cy;
                const float v = 0.5f + (t - 0.5f) * scaleV;
                verts.push_back({centerX + xRot, y, centerZ + zRot,
                                 0.5f + s * scaleU, v});
            }
        }
        for (int c = 0; c < kSegments; ++c) {
            const unsigned int tl = (unsigned int)(c * 2);
            const unsigned int bl = tl + 1;
            const unsigned int tr = tl + 2;
            const unsigned int br = tl + 3;
            indices.push_back(tl); indices.push_back(bl); indices.push_back(tr);
            indices.push_back(tr); indices.push_back(bl); indices.push_back(br);
        }

        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = (UINT)(verts.size() * sizeof(ScreenVertex));
        vbd.Usage = D3D11_USAGE_IMMUTABLE;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vinit{};
        vinit.pSysMem = verts.data();
        HRESULT hr = device_->CreateBuffer(&vbd, &vinit, &screensGpu_[i].vb);
        if (FAILED(hr)) {
            lastError_ = L"Could not create a screen vertex buffer: " + hresultText(hr);
            releaseGeometry();
            return false;
        }
        D3D11_BUFFER_DESC ibd{};
        ibd.ByteWidth = (UINT)(indices.size() * sizeof(unsigned int));
        ibd.Usage = D3D11_USAGE_IMMUTABLE;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA iinit{};
        iinit.pSysMem = indices.data();
        hr = device_->CreateBuffer(&ibd, &iinit, &screensGpu_[i].ib);
        if (FAILED(hr)) {
            lastError_ = L"Could not create a screen index buffer: " + hresultText(hr);
            releaseGeometry();
            return false;
        }
        screensGpu_[i].indexCount = (UINT)indices.size();
        screensGpu_[i].texWidth = texW;
        screensGpu_[i].texHeight = texH;
        screensGpu_[i].yaw = yaw;
        screensGpu_[i].centerX = centerX;
    }

    geomScreenCount_ = count;
    geomAspect_ = (int)aspect;
    geomDistance_ = distance;
    geomSize_ = size;
    geomCurvature_ = curvature;
    geomGap_ = gap;
    geomSourceAspect_[0] = sourceAspectKey[0];
    geomSourceAspect_[1] = sourceAspectKey[1];
    geomSourceAspect_[2] = sourceAspectKey[2];
    geometryValid_ = true;
    return true;
}

void Renderer::mapConstants(const Mat4& viewProj) {
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(context_->Map(constantBuffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        SceneConstants* c = (SceneConstants*)mapped.pData;
        c->viewProj = viewProj;
        context_->Unmap(constantBuffer_.Get(), 0);
    }
    ID3D11Buffer* cb = constantBuffer_.Get();
    context_->VSSetConstantBuffers(0, 1, &cb);
}

void Renderer::drawScreens(const Mat4& viewProj, int screenCount) {
    ID3D11SamplerState* samplers[] = {sampler_.Get()};
    context_->PSSetSamplers(0, 1, samplers);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetInputLayout(screenLayout_.Get());
    context_->VSSetShader(screenVs_.Get(), nullptr, 0);
    context_->PSSetShader(screenPs_.Get(), nullptr, 0);
    for (int i = 0; i < screenCount; ++i) {
        if (!screensGpu_[i].vb || !screensGpu_[i].ib) continue;
        ID3D11ShaderResourceView* srv = nullptr;
        if (slots_[i].spec.kind == ScreenSourceSpec::Kind::Black) {
            srv = blackTexture_.srv.Get();
        } else if (!slots_[i].usingPattern && slots_[i].capture) {
            srv = slots_[i].capture->srv();
        } else {
            srv = slots_[i].pattern.srv.Get();
        }
        if (!srv) continue;
        UINT stride = sizeof(ScreenVertex);
        UINT offset = 0;
        ID3D11Buffer* vb = screensGpu_[i].vb.Get();
        context_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        context_->IASetIndexBuffer(screensGpu_[i].ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        context_->PSSetShaderResources(0, 1, &srv);
        context_->DrawIndexed(screensGpu_[i].indexCount, 0, 0);
    }
}

void Renderer::renderEye(ID3D11RenderTargetView* rtv, int width, int height, int x, int y, int viewW, int viewH,
                          const Quat& camera, const Mat4& proj, const Vec3& eyeOffset, int screenCount) {
    (void)rtv; (void)width; (void)height;
    D3D11_VIEWPORT vp{};
    vp.TopLeftX = (float)x;
    vp.TopLeftY = (float)y;
    vp.Width = (float)viewW;
    vp.Height = (float)viewH;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    context_->RSSetViewports(1, &vp);
    const Mat4 view = Mat4::viewFromCamera(camera, eyeOffset);
    const Mat4 viewProj = Mat4::multiply(proj, view);
    mapConstants(viewProj);
    drawScreens(viewProj, screenCount);
}

void Renderer::drawScene(ID3D11RenderTargetView* rtv, int width, int height, const Quat& camera,
                         const Settings& settings, bool preview) {
    if (!rtv) return;
    if (!ensureGeometry(settings)) return;
    const int screenCount = geomScreenCount_;

    // ImGui may still have the previous preview SRV bound. Unbind SRVs before
    // binding a render target again.
    ID3D11ShaderResourceView* nullSrvs[8] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    context_->PSSetShaderResources(0, 8, nullSrvs);

    ID3D11RenderTargetView* rtvs[] = {rtv};
    context_->OMSetRenderTargets(1, rtvs, nullptr);
    float clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    if (preview) {
        clear[0] = 0.018f;
        clear[1] = 0.025f;
        clear[2] = 0.040f;
        clear[3] = 1.0f;
    }
    context_->ClearRenderTargetView(rtv, clear);
    context_->RSSetState(rasterizer_.Get());

    if (preview) {
        const float aspect = (float)width / (float)height;
        // Show the whole layout with a comfortable margin around it. This is a
        // wider FOV than the glasses output, just for the desktop preview.
        const float a = aspectRatio((AspectMode)geomAspect_);
        const float sw = kBaseScreenHeight * geomSize_ * a;
        const float halfSpan = ((float)(screenCount - 1) * 0.5f) * (sw + geomGap_) + sw * 0.5f;
        float hfov = 2.0f * std::atan((halfSpan + 0.35f) / geomDistance_) + degToRad(8.0f);
        hfov = clampf(hfov, degToRad(55.0f), degToRad(150.0f));
        const Mat4 proj = Mat4::perspectiveFovX(hfov, aspect, kNearZ, kFarZ);
        const Mat4 view = Mat4::viewFromCamera(camera, Vec3{});
        const Mat4 viewProj = Mat4::multiply(proj, view);
        mapConstants(viewProj);

        // Ground grid for spatial cues in the preview only. The glasses output
        // stays black so the real world remains visible through the optics.
        if (gridVb_ && gridVertexCount_ > 0) {
            D3D11_VIEWPORT vp{};
            vp.TopLeftX = 0;
            vp.TopLeftY = 0;
            vp.Width = (float)width;
            vp.Height = (float)height;
            vp.MinDepth = 0.0f;
            vp.MaxDepth = 1.0f;
            context_->RSSetViewports(1, &vp);
            UINT stride = sizeof(GridVertex);
            UINT offset = 0;
            ID3D11Buffer* vb = gridVb_.Get();
            context_->IASetInputLayout(gridLayout_.Get());
            context_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
            context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            context_->VSSetShader(gridVs_.Get(), nullptr, 0);
            context_->PSSetShader(gridPs_.Get(), nullptr, 0);
            context_->Draw(gridVertexCount_, 0);
        }
        drawScreens(viewProj, screenCount);
        return;
    }

    // Glasses output.
    const bool sbs = targetIsSbs_;
    const float aspect = sbs ? ((float)targetWidth_ * 0.5f / (float)targetHeight_)
                             : ((float)targetWidth_ / (float)targetHeight_);
    const float hfov = glassesFovX(settings.glassesFovDiagonalDeg, aspect);
    const Mat4 proj = Mat4::perspectiveFovX(hfov, aspect, kNearZ, kFarZ);
    if (sbs) {
        renderEye(rtv, targetWidth_, targetHeight_, 0, 0, targetWidth_ / 2, targetHeight_, camera, proj,
                  Vec3{-kIpd * 0.5f, 0.0f, 0.0f}, screenCount);
        renderEye(rtv, targetWidth_, targetHeight_, targetWidth_ / 2, 0, targetWidth_ / 2, targetHeight_, camera, proj,
                  Vec3{kIpd * 0.5f, 0.0f, 0.0f}, screenCount);
    } else {
        renderEye(rtv, targetWidth_, targetHeight_, 0, 0, targetWidth_, targetHeight_, camera, proj,
                  Vec3{}, screenCount);
    }
}

bool Renderer::renderPreview(int width, int height, const Quat& camera, const Settings& settings) {
    if (!device_ || width <= 0 || height <= 0) return false;
    if (!ensurePreview(width, height)) return false;
    drawScene(previewRtv_.Get(), previewWidth_, previewHeight_, camera, settings, true);
    return lastError_.empty() || geometryValid_;
}

bool Renderer::renderTarget(const Quat& camera, const Settings& settings) {
    if (!targetSwapChain_ || !targetRtv_) return false;
    drawScene(targetRtv_.Get(), targetWidth_, targetHeight_, camera, settings, false);
    HRESULT hr = targetSwapChain_->Present(1, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        lastError_ = L"The glasses output device was removed.";
        return false;
    }
    return true;
}

bool Renderer::savePreviewBmp(const std::wstring& path, std::wstring* error) {
    if (!previewTexture_) {
        if (error) *error = L"No preview has been rendered yet.";
        return false;
    }
    return saveTextureBmp(previewTexture_.Get(), path, error);
}

bool Renderer::saveMainBmp(const std::wstring& path, std::wstring* error) {
    if (!mainSwapChain_) {
        if (error) *error = L"No main swap chain.";
        return false;
    }
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer;
    HRESULT hr = mainSwapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (FAILED(hr)) {
        if (error) *error = L"Could not access the main back buffer.";
        return false;
    }
    return saveTextureBmp(backBuffer.Get(), path, error);
}

bool Renderer::saveTextureBmp(ID3D11Texture2D* source, const std::wstring& path, std::wstring* error) {
    if (!source) {
        if (error) *error = L"No texture to save.";
        return false;
    }
    D3D11_TEXTURE2D_DESC srcDesc{};
    source->GetDesc(&srcDesc);
    D3D11_TEXTURE2D_DESC td = srcDesc;
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    HRESULT hr = device_->CreateTexture2D(&td, nullptr, &staging);
    if (FAILED(hr)) {
        if (error) *error = L"Could not create a staging texture for the screenshot.";
        return false;
    }
    context_->CopyResource(staging.Get(), source);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        if (error) *error = L"Could not map the staging texture.";
        return false;
    }
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) {
        context_->Unmap(staging.Get(), 0);
        if (error) *error = L"Could not open the screenshot file.";
        return false;
    }
    const int w = (int)srcDesc.Width;
    const int h = (int)srcDesc.Height;
    const int rowBytes = w * 3;
    const int padding = (4 - (rowBytes % 4)) % 4;
    const DWORD imageSize = (DWORD)((rowBytes + padding) * h);
    BITMAPFILEHEADER bfh{};
    BITMAPINFOHEADER bih{};
    bfh.bfType = 0x4D42;
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize = bfh.bfOffBits + imageSize;
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = w;
    bih.biHeight = h;
    bih.biPlanes = 1;
    bih.biBitCount = 24;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = imageSize;
    fwrite(&bfh, sizeof(bfh), 1, f);
    fwrite(&bih, sizeof(bih), 1, f);
    std::vector<unsigned char> row((size_t)(rowBytes + padding), 0);
    const unsigned char* base = (const unsigned char*)mapped.pData;
    // Treat both R8G8B8A8 (render targets) and B8G8R8A8 sources uniformly.
    const bool bgra = srcDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || srcDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    for (int y = h - 1; y >= 0; --y) {
        const unsigned char* src = base + (size_t)y * mapped.RowPitch;
        for (int x = 0; x < w; ++x) {
            row[(size_t)x * 3 + 0] = src[(size_t)x * 4 + (bgra ? 0 : 2)];
            row[(size_t)x * 3 + 1] = src[(size_t)x * 4 + 1];
            row[(size_t)x * 3 + 2] = src[(size_t)x * 4 + (bgra ? 2 : 0)];
        }
        fwrite(row.data(), (size_t)(rowBytes + padding), 1, f);
    }
    fclose(f);
    context_->Unmap(staging.Get(), 0);
    return true;
}
bool Renderer::screenUsingPattern(int index) const {
    if (index < 0 || index >= 3) return true;
    return slots_[index].usingPattern;
}
bool Renderer::screenUsingBlack(int index) const {
    if (index < 0 || index >= 3) return false;
    return slots_[index].spec.kind == ScreenSourceSpec::Kind::Black;
}
std::wstring Renderer::screenError(int index) const {
    if (index < 0 || index >= 3) return {};
    return slots_[index].error;
}

} // namespace nebula

