// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "settings.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <string>

namespace nebula {

struct StaticTexture {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    int width = 0;
    int height = 0;
};

// Builds a desktop-like calibration/test card for one virtual screen. The
// texture's aspect ratio matches the requested layout, so it can be displayed
// without letterboxing.
bool createTestPatternTexture(ID3D11Device* device, int displayIndex, AspectMode aspect, bool hasMonitorSource,
                              StaticTexture& out, std::wstring* error = nullptr);

} // namespace nebula
