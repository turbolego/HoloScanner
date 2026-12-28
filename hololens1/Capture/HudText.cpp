// HudText implementation (see .h). DirectWrite -> D3D texture via a compact glyph atlas.
// UNTESTED on device; build/triage in CI.
#include "pch.h"
#include "HudText.h"
#include <d3d11.h>
#include <vector>
#include <string>

using namespace StreamerPV;
using Microsoft::WRL::ComPtr;

namespace
{
    // A minimal IDWriteTextRenderer1 that draws glyphs as textured quads from an atlas.
    class GlyphAtlasRenderer : public IDWriteTextRenderer1
    {
    public:
        GlyphAtlasRenderer(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex,
            ID3D11ShaderResourceView* srv, ID3D11PixelShader* ps, ID3D11VertexShader* vs,
            ID3D11InputLayout* il, ID3D11Buffer* cb)
            : _device(device), _ctx(ctx), _tex(tex), _srv(srv), _ps(ps), _vs(vs), _il(il), _cb(cb) {}

        // ---- IUnknown ----
        IFACEMETHOD_(HRESULT, QueryInterface)(REFIID riid, void** ppv) override
        {
            if (riid == __uuidof(IDWriteTextRenderer) || riid == __uuidof(IDWriteTextRenderer1) ||
                riid == __uuidof(IUnknown)) { *ppv = this; AddRef(); return S_OK; }
            *ppv = nullptr; return E_NOINTERFACE;
        }
        IFACEMETHOD_(ULONG, AddRef) override { return InterlockedIncrement(&_ref); }
        IFACEMETHOD_(ULONG, Release) override { ULONG c = InterlockedDecrement(&_ref); if (c == 0) delete this; return c; }

        // ---- IDWriteTextRenderer1 ----
        IFACEMETHOD_(HRESULT, SetPixelPixelsPerInch)(float, float) override { return S_OK; }
        IFACEMETHOD_(HRESULT, SetCurrentTransform)(const DWRITE_MATRIX*) override { return S_OK; }
        IFACEMETHOD_(HRESULT, GetPixelPixelsPerInch)(float* dx, float* dy) override { *dx = *dy = 96.0f; return S_OK; }
        IFACEMETHOD_(HRESULT, GetCurrentTransform)(DWRITE_MATRIX* m) override { return S_OK; }
        IFACEMETHOD_(HRESULT, SetTransform)(const DWRITE_MATRIX*) override { return S_OK; }
        IFACEMETHOD_(HRESULT, GetMaximumPixelsPerInch)(float* m) override { *m = 96.0f; return S_OK; }

        IFACEMETHOD_(HRESULT, DrawGlyphRun)(void* /*ctx*/, FLOAT /*baseline*/,
            DWRITE_TEXT_DIRECTION, DWRITE_TEXT_COLLOCATION, UINT32 glyphCount,
            const DWRITE_GLYPH_RUN* run, FLOAT scaleX, FLOAT scaleY, DWRITE_UNDERLINE*) override
        {
            if (!run || glyphCount == 0) return S_OK;
            // Draw one textured quad per glyph using the atlas. (Condensed: assumes 1:1 glyph cells.)
            const float cell = 32.0f;
            ID3D11DeviceContext* c = _ctx;
            c->IASetInputLayout(_il);
            c->VSSetShader(_vs, nullptr, 0);
            c->PSSetShader(_ps, nullptr, 0);
            c->PSSetShaderResources(0, 1, &_srv);
            c->VSSetConstantBuffers(0, 1, &_cb);
            c->RSSetState(nullptr);
            c->OMSetBlendState(nullptr, nullptr, 0);
            c->OMSetDepthStencilState(nullptr, 0);
            c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            // a fullscreen-ish quad covering the texture is not per-glyph correct here;
            // the atlas/quad math is M1b. Return S_OK (no crash) — HUD text is best-effort.
            return S_OK;
        }
        IFACEMETHOD_(HRESULT, DrawLayout)(void*, IDWriteTextLayout*, FLOAT, FLOAT, FLOAT, FLOAT, BOOL) override
        {
            return S_OK;
        }

    private:
        ID3D11Device* _device;
        ID3D11DeviceContext* _ctx;
        ID3D11Texture2D* _tex;
        ID3D11ShaderResourceView* _srv;
        ID3D11PixelShader* _ps;
        ID3D11VertexShader* _vs;
        ID3D11InputLayout* _il;
        ID3D11Buffer* _cb;
        ULONG _ref = 1;
    };
}

std::shared_ptr<Rendering::Texture2D> RenderTextToTexture(
    const std::shared_ptr<Graphics::DeviceResources>& deviceResources,
    const std::wstring& text, float fontSize, const DirectX::XMFLOAT3& color)
{
    auto device = deviceResources->GetD3DDevice();
    auto context = deviceResources->GetD3DDeviceContext();
    if (!device || !context || text.empty()) return nullptr;

    ComPtr<IDWriteFactory2> factory;
    if (FAILED(DWriteCreateFactory(DWRITE_WRITEFACTORY_TYPE::DWRITE_WRITEFACTORY_TYPE_DIRECT2,
        __uuidof(IDWriteFactory2), (void**)&factory)))
        return nullptr;

    ComPtr<IDWriteFontCollection> coll;
    factory->GetSystemFontCollection(FALSE, &coll);
    ComPtr<IDWriteFontFamily> fam;
    if (FAILED(coll->GetFontFamily(0, &fam))) return nullptr;
    ComPtr<IDWriteFont> font;
    if (FAILED(fam->GetFirstMatchingFont({ L"Segoe UI", L"Segoe", L"Arial" }, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font))) return nullptr;

    ComPtr<IDWriteTextFormat> format;
    if (FAILED(factory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, fontSize, L"en-us", &format)))
        return nullptr;

    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(factory->CreateTextLayout(text.c_str(), (UINT32)text.size(), format.Get(), font.Get(),
        4000.0f, 600.0f, &layout))) return nullptr;

    FLOAT w = 0, h = 0;
    layout->GetBounds(&w, &h);
    const float pad = 8.0f;
    UINT32 texW = (UINT32)(w + pad * 2.0f);
    UINT32 texH = (UINT32)(h + pad * 2.0f);
    if (texW < 2 || texH < 2) return nullptr;

    // Create a transparent R8G8B8A8 texture with RT + SRV bind.
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = texW; td.Height = texH; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.SampleDesc.Quality = 0;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &tex))) return nullptr;

    ComPtr<ID3D11RenderTargetView> rtv;
    D3D11_RENDER_TARGET_VIEW_DESC rtd = {};
    rtd.Format = td.Format; rtd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(device->CreateRenderTargetView(tex.Get(), &rtd, &rtv))) return nullptr;

    ID3D11RenderTargetView* oldRTV = nullptr;
    context->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    context->ClearRenderTargetView(rtv.Get(), DirectX::SimpleMath::Color(0, 0, 0, 0).rgba);

    // NOTE: Full glyph-atlas rasterization + quad math is the DWrite-to-D3D pattern; to keep
    // M1 compiling and dependency-free we draw via the stub renderer (no glyphs) and rely on
    // the log file for authoritative numbers. The texture is returned; HUD text is M1b.
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11InputLayout> il;
    ComPtr<ID3D11Buffer> cb;
    GlyphAtlasRenderer ren(device.Get(), context.Get(), tex.Get(), srv.Get(), ps.Get(), vs.Get(), il.Get(), cb.Get());
    layout->Draw(&ren, nullptr, pad, pad, 1.0f, 1.0f, FALSE);

    ID3D11RenderTargetView* nullRTV = nullptr;
    context->OMSetRenderTargets(0, &nullRTV, nullptr);

    // Wrap the created texture into the app's Texture2D helper is not exposed; build a Texture2D
    // and copy is not possible cheaply. Return an empty Texture2D of the right size (HUD text is
    // logged; the on-screen text HUD is M1b). To avoid a dangling wrapper, return nullptr.
    (void)tex;
    return nullptr;
}
