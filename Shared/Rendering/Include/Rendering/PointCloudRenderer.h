// PointCloudRenderer — renders a 3D point cloud as a hologram (HL1 x86 UWP, C++/CX).
// Mirrors Rendering::SlateRenderer's contract: model constant buffer at VS slot 0, the
// holographic view/proj (bound by AppMainBase) at VS slot 1, render target + viewport set
// per camera by AppMainBase. Uses runtime-compiled shaders + a pass-through geometry shader
// (HL1/RS1 has no VPRT). Point primitive. See docs.
#pragma once
#include "pch.h"
#include <vector>

namespace Rendering
{
    class PointCloudRenderer   // native C++ (uses std::/ComPtr/native DeviceResources)
    {
    public:
        PointCloudRenderer(const std::shared_ptr<Graphics::DeviceResources>& deviceResources);

        void CreateDeviceDependentResources();
        void ReleaseDeviceDependentResources();

        // Replace the cloud (in meters). Call on the render thread. Empty = hide.
        void Update(const std::vector<DirectX::XMFLOAT3>& points, const DirectX::XMFLOAT3& color);

        void Render();

    private:
        struct Vertex { DirectX::XMFLOAT3 Position; DirectX::XMFLOAT3 Color; };

        Microsoft::WRL::ComPtr<ID3D11VertexShader> _vs;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> _ps;
        Microsoft::WRL::ComPtr<ID3D11GeometryShader> _gs;
        Microsoft::WRL::ComPtr<ID3D11GeometryShader> _gsExpand;  // expanding (billboard) GS; null => pass-through _gs
        // expanding (billboard) GS; null => use pass-through _gs
        // expanding (billboard) GS; null => use pass-through _gs
        Microsoft::WRL::ComPtr<ID3D11InputLayout> _inputLayout;
        Microsoft::WRL::ComPtr<ID3D11Buffer> _modelConstantBuffer;
        Microsoft::WRL::ComPtr<ID3D11Buffer> _pointBuffer;
        Microsoft::WRL::ComPtr<ID3D11VertexShader> _vsNoGs;   // VPRT path (no GS)
        std::shared_ptr<Graphics::DeviceResources> _deviceResources;
        int _pointCount = 0;
        bool _resourcesCreated = false;
        DirectX::XMFLOAT4X4 _model = DirectX::XMFLOAT4X4(1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1);
        DirectX::XMFLOAT3 _color = DirectX::XMFLOAT3(0.2f, 0.8f, 1.0f);
    };
}
