// PointCloudRenderer implementation (see .h). Mirrors Rendering::SlateRenderer's contract:
// model constant buffer at VS slot 0; holographic view/proj (bound by AppMainBase) at VS slot 1;
// render target + viewport set per camera by AppMainBase. Runtime shaders; pass-through GS when
// VPRT is unavailable. UNTESTED on device — build/triage in CI.
#include "pch.h"
#include "Rendering/PointCloudRenderer.h"

#include <d3dcompiler.h>
#include <cstring>

using namespace Rendering;
using namespace DirectX;

namespace
{
    const char* kPointVS = R"(
        cbuffer Model : register(b0) { float4x4 gModel; };
        cbuffer ViewProjection : register(b1) { float4x4 gViewProjection[2]; };
        struct VSIn { float3 pos : POSITION; float3 color : COLOR; };
        struct VSOut { float4 pos : SV_Position; float3 color : COLOR; uint rt : SV_RenderTargetArrayIndex; };
        VSOut main(VSIn i)
        {
            VSOut o;
            float4 w = mul(gModel, float4(i.pos, 1.0));
            o.pos = mul(gViewProjection[0], w);
            o.color = i.color;
            o.rt = 0;
            return o;
        }
    )";
const char* kPointGSExpand = R"(
    struct GSIn { float4 pos : SV_Position; float3 color : COLOR; uint rt : SV_RenderTargetArrayIndex; };
    struct GSOut { float4 pos : SV_Position; float3 color : COLOR; uint rt : SV_RenderTargetArrayIndex; };
    [maxvertexcount(4)]
    GSOut main(point GSIn i[1])
    {
        GSOut o;
        float w = i[0].pos.w;
        if (w < 1e-6) w = 1e-6;
        float2 ndc = i[0].pos.xy / w;
        float2 h = float2(0.004, 0.004);
        float2 bl = ndc - h;
        float2 tl = ndc + float2(-h.x, h.y);
        float2 tr = ndc + h;
        float2 br = ndc + float2(h.x, -h.y);
        o.pos = float4(bl * w, i[0].pos.z, w); o.color = i[0].color; o.rt = i[0].rt; EmitVertex();
        o.pos = float4(tl * w, i[0].pos.z, w); o.color = i[0].color; o.rt = i[0].rt; EmitVertex();
        o.pos = float4(tr * w, i[0].pos.z, w); o.color = i[0].color; o.rt = i[0].rt; EmitVertex();
        o.pos = float4(br * w, i[0].pos.z, w); o.color = i[0].color; o.rt = i[0].rt; EmitVertex();
        EndPrimitive();
        return o;
    }
)";
    const char* kPointPS = R"(
        float4 main(float4 pos : SV_Position, float3 color : COLOR) : SV_Target
        {
            return float4(color, 1.0);
        }
    )";
    const char* kPointGS = R"(
        struct GSIn { float4 pos : SV_Position; float3 color : COLOR; uint rt : SV_RenderTargetArrayIndex; };
        struct GSOut { float4 pos : SV_Position; float3 color : COLOR; uint rt : SV_RenderTargetArrayIndex; };
        [maxvertexcount(1)]
        GSOut main(point GSIn i[1])
        {
            GSOut o;
            o.pos = i[0].pos;
            o.color = i[0].color;
            o.rt = i[0].rt;
            return o;
        }
    )";

    bool CompileBlob(ID3D11Device* device, const char* src, const char* shim, const char* name,
        ID3DBlob** outBlob, std::wstring& log)
    {
        (void)log; (void)device; (void)shim;
        ID3DBlob* err = nullptr;
        HRESULT hr = D3DCompile(src, strlen(src), name, nullptr, nullptr, nullptr, nullptr, 0, 0, outBlob, &err);
        if (FAILED(hr))
        {
            // (skip logging the shader error text to avoid narrow/wide conversion)
            if (err) err->Release();
            return false;
        }
        if (err) err->Release();
        return true;
    }
}

PointCloudRenderer::PointCloudRenderer(const std::shared_ptr<Graphics::DeviceResources>& deviceResources)
    : _deviceResources(deviceResources)
{
}

void PointCloudRenderer::CreateDeviceDependentResources()
{
    auto device = _deviceResources->GetD3DDevice();
    if (!device) return;

    std::wstring log;

    ID3DBlob* vsBlob = nullptr; ID3DBlob* psBlob = nullptr; ID3DBlob* gsBlob = nullptr;
    bool ok = CompileBlob(device, kPointVS, "vs_5_0", "pointVS", &vsBlob, log);
    ok = ok && CompileBlob(device, kPointPS, "ps_5_0", "pointPS", &psBlob, log);
    ok = ok && CompileBlob(device, kPointGS, "gs_5_0", "pointGS", &gsBlob, log);
    if (!ok)
    {
        // log via debug output
        wchar_t buf[2048]; swprintf_s(buf, L"[PointCloud] shader compile failed: %s\n", log.c_str());
        OutputDebugStringW(buf);
        return;
    }

    device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &_vs);
    device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &_ps);
    device->CreateGeometryShader(gsBlob->GetBufferPointer(), gsBlob->GetBufferSize(), nullptr, &_gs);
    // optional: expanding (billboard) GS; fall back to pass-through _gs if this fails to compile
    ID3DBlob* gsExpBlob = nullptr;
    if (CompileBlob(device, kPointGSExpand, "gs_5_0", "pointGSExpand", &gsExpBlob, log))
    {
        device->CreateGeometryShader(gsExpBlob->GetBufferPointer(), gsExpBlob->GetBufferSize(), nullptr, &_gsExpand);
        gsExpBlob->Release();
    }
    else { if (gsExpBlob) gsExpBlob->Release(); }

    vsBlob->Release(); psBlob->Release(); gsBlob->Release();

    // input layout: POSITION(float3), COLOR(float3) — re-compile VS to get the byte code blob.
    ID3DBlob* vsBlob2 = nullptr; ID3DBlob* err2 = nullptr;
    if (D3DCompile(kPointVS, strlen(kPointVS), "pointVS", nullptr, nullptr, nullptr, nullptr, 0, 0, &vsBlob2, &err2) == S_OK && vsBlob2)
    {
        D3D11_INPUT_ELEMENT_DESC desc2[2];
        desc2[0] = { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, Position), D3D11_INPUT_PER_VERTEX_DATA, 0 };
        desc2[1] = { "COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, Color), D3D11_INPUT_PER_VERTEX_DATA, 0 };
        device->CreateInputLayout(desc2, 2, vsBlob2->GetBufferPointer(), vsBlob2->GetBufferSize(), &_inputLayout);
        vsBlob2->Release();
    }
    if (err2) err2->Release();

    // model constant buffer (b0): float4x4
    D3D11_BUFFER_DESC mb = {};
    mb.ByteWidth = sizeof(XMFLOAT4X4);
    mb.Usage = D3D11_USAGE_DEFAULT;
    mb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    device->CreateBuffer(&mb, nullptr, &_modelConstantBuffer);

    // dynamic point vertex buffer
    D3D11_BUFFER_DESC pb = {};
    pb.ByteWidth = 0; // set in Update
    pb.Usage = D3D11_USAGE_DYNAMIC;
    pb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    pb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    device->CreateBuffer(&pb, nullptr, &_pointBuffer);

    _resourcesCreated = true;
}

void PointCloudRenderer::ReleaseDeviceDependentResources()
{
    _pointBuffer.Reset();
    _modelConstantBuffer.Reset();
    _inputLayout.Reset();
    _gs.Reset(); _ps.Reset(); _vs.Reset(); _vsNoGs.Reset();
    _resourcesCreated = false;
    _pointCount = 0;
}

void PointCloudRenderer::Update(const std::vector<DirectX::XMFLOAT3>& points, const DirectX::XMFLOAT3& color)
{
    _color = color;
    _pointCount = (int)points.size();
    if (!_resourcesCreated || _pointBuffer == nullptr) return;

    auto context = _deviceResources->GetD3DDeviceContext();
    if (!context) return;

    D3D11_MAPPED_SUBRESOURCE map;
    if (FAILED(context->Map(_pointBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return;
    Vertex* dst = (Vertex*)map.pData;
    size_t n = (size_t)_pointCount;
    for (size_t i = 0; i < n; ++i)
    {
        dst[i].Position = points[i];
        dst[i].Color = _color;
    }
    context->Unmap(_pointBuffer.Get(), 0);
}

void PointCloudRenderer::Render()
{
    if (!_resourcesCreated || _pointBuffer == nullptr || _pointCount <= 0) return;

    auto context = _deviceResources->GetD3DDeviceContext();
    if (!context) return;

    // set model matrix (identity by default; translate/scale as needed)
    D3D11_MAPPED_SUBRESOURCE mmap;
    if (SUCCEEDED(context->Map(_modelConstantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mmap)))
    {
        memcpy(mmap.pData, &_model, sizeof(XMFLOAT4X4));
        context->Unmap(_modelConstantBuffer.Get(), 0);
    }

    // shader: prefer GS path; if we later add VPRT we could use _vsNoGs. Use GS (works on RS1).
    context->IASetInputLayout(_inputLayout.Get());
    ID3D11VertexShader* vs = _vs.Get();
    context->VSSetShader(vs, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, _modelConstantBuffer.GetAddressOf());  // b0 = model; b1 = view/proj (from AppMainBase)
    ID3D11GeometryShader* gs = (_gsExpand != nullptr) ? _gsExpand.Get() : _gs.Get();
    context->GSSetShader(gs, nullptr, 0);
    ID3D11PixelShader* ps = _ps.Get();
    context->PSSetShader(ps, nullptr, 0);

    UINT stride = sizeof(Vertex);
    UINT offset = 0;
    context->IASetVertexBuffers(0, 1, _pointBuffer.GetAddressOf(), &stride, &offset);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    context->Draw(_pointCount, 0);
}
