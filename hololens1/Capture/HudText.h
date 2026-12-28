// HudText — render a string to a transparent D3D texture via DirectWrite (glyph atlas).
// HL1 x86 UWP. Used by AppMain for the on-screen min/max/FPS/mode HUD. Untested on device.
#pragma once
#include "pch.h"
#include <DirectWrite.h>
#include <wrl/client.h>

namespace StreamerPV
{
    // Creates a Texture2D (R8G8B8A8, transparent background) rendering `text` at `fontSize`.
    // Returns nullptr on failure (caller logs; min/max still written to the log file).
    // Must be called on the render thread with a valid device+context in deviceResources.
    std::shared_ptr<Rendering::Texture2D> RenderTextToTexture(
        const std::shared_ptr<Graphics::DeviceResources>& deviceResources,
        const std::wstring& text, float fontSize, const DirectX::XMFLOAT3& color);
}
