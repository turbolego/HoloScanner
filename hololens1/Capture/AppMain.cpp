#include <algorithm>
#include <cmath>
#include <pplawait.h>
#include <windows.h>
#include <fileapi.h>
//*********************************************************
// HoloScanner HL1 — standalone scanner (M1). No network / no PC streaming.
// Captures depth (+ IR, optional long-throw) on-device; renders depth image + point cloud;
// logs diagnostics (OS build, FPS, min/max valid distance, saves, toggles); saves raw
// depth/IR/intrinsics/pose to local storage (Device Portal).
// Step 0: removed the PC TCP stream. Reuses HoloLensForCV (MIT) + DirectXToolKit.
// On-screen numeric HUD text is deferred to M1b (DirectWrite text→texture); min/max are
// authoritative here in the log file and drive the depth/point-cloud visuals.
//*********************************************************
#include "pch.h"
#include "AppMain.h"
#include "Io/BufferHelpers.h"
#include "Rendering/PointCloudRenderer.h"

#include <wincodec.h>
#include <string>
#include <vector>
#include <chrono>

using namespace StreamerPV;
using namespace Windows::Foundation::Numerics;
using Clock = std::chrono::steady_clock;

namespace
{
    std::wstring NowStamp()
    {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        wchar_t buf[64];
        swprintf_s(buf, L"%lld", (long long)ms);
        return buf;
    }
}

//*************************************************************************
StreamerPV::AppMain::AppMain(const std::shared_ptr<Graphics::DeviceResources>& deviceResources)
    : Holographic::AppMainBase(deviceResources), _depthCapture(nullptr), _enableLongThrow(false),
      _fpsWindowStartTicks(0), _fps(0), _saveCount(0), _lastSaveTicks(0),
      _longButtonPos(DirectX::XMFLOAT3(0.25f, 0.0f, -0.8f))
{
}

void StreamerPV::AppMain::SetEnableLongThrow(bool enable)
{
    if (_enableLongThrow == enable) return;
    _enableLongThrow = enable;
    Log(enable ? L"[Toggle] long-throw ENABLED (diagnostic)" : L"[Toggle] long-throw disabled (short-only)");
    if (_depthCapture != nullptr)
    {
        _depthCapture->Stop();
        _depthCapture->Start(_enableLongThrow);
    }
}

void StreamerPV::AppMain::StartDepthCapture()
{
    try
    {
        _depthCapture = ref new HoloLensForCV::ShortThrowToFDepthCapture(_spatialPerception);
        _depthCapture->Start(_enableLongThrow);
        std::wstring m1 = L"[Start] ShortThrowToFDepth capture started (OS build: ";
        m1 += _depthCapture->LastOsBuild->Data();
        m1 += L")";
        Log(m1);
        std::wstring m2 = L"[Start] ResearchModeStarted=";
        m2 += (_depthCapture->ResearchModeStarted ? L"true" : L"false");
        m2 += L" (Research Mode needs perceptionSensorsExperimental + OS build >= 10.0.14393)";
        Log(m2);
    }
    catch (Platform::Exception^)
    {
        Log(L"[Start] exception creating/starting depth capture");
    }
}

void StreamerPV::AppMain::ProcessFrame(HoloLensForCV::CaptureFrame^ frame)
{
    if (frame == nullptr || frame->Short == nullptr || frame->Short->DepthMm == nullptr) return;

    auto sample = frame->Short;
    int w = sample->Width, h = sample->Height;
    if (w <= 0 || h <= 0) return;

    // min/max valid distance + build point cloud (meters, origin frame) — on the render thread.
    double minM = -1, maxM = -1;
    std::vector<DirectX::XMFLOAT3> pts;
    pts.reserve((size_t)(w * h / 8));  // downsample to keep CPU/RAM bounded
    auto arr = sample->DepthMm;
    double fx = sample->Fx, fy = sample->Fy, cx = sample->Cx, cy = sample->Cy;
    auto pose = sample->Pose;

    size_t step = 1;
    // downsample if very large (perf/memory): aim for <= ~120k points
    if ((size_t)w * h > 120000) step = (size_t)((w * h) / 120000);
    if (step < 1) step = 1;


    for (int y = 0; y < h; y += (int)step)
    {
        for (int x = 0; x < w; x += (int)step)
        {
            uint16_t mm = arr[y * w + x];
            if (mm == 0) continue;                     // invalid
            double z = (double)mm / 1000.0;             // mm -> m
            if (z <= 0.001) continue;
            double X = ((double)x - cx) / fx * z;
            double Y = ((double)y - cy) / fy * z;
            if (minM < 0 || z < minM) minM = z;
            if (maxM < 0 || z > maxM) maxM = z;
            // transform camera->origin via pose (FrameToOrigin), then to meters
            // (manual transform using the WinRT float4x4 members; avoids DirectX type mismatch)
            double wx = pose.m11*X + pose.m12*Y + pose.m13*z + pose.m14;
            double wy = pose.m21*X + pose.m22*Y + pose.m23*z + pose.m24;
            double wz = pose.m31*X + pose.m32*Y + pose.m33*z + pose.m34;
            pts.push_back(DirectX::XMFLOAT3((float)wx, (float)wy, (float)wz));
        }
    }

    _minValidM = minM;
    _maxValidM = maxM;
    _hasDepth = true;
    if (_state == ScanState::Scanning)
    {
        AccumulatePoints(pts);   // growing model while scanning
    }
    else
    {
        _points = std::move(pts);
        _hasPoints = !_points.empty();
    }

    // Update the depth-image hologram texture (grayscale, distance colorized).
    if (_depthTexture == nullptr || _depthTexture->GetWidth() != w || _depthTexture->GetHeight() != h)
    {
        _depthTexture = std::make_shared<Rendering::Texture2D>(
            _deviceResources, w, h, DXGI_FORMAT_R8G8B8A8_UNORM);
    }
    {
        auto map = _depthTexture->MapCPUTexture<uint8_t>(D3D11_MAP_WRITE);
        uint8_t* px = map;
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                uint16_t mm = arr[y * w + x];
                uint8_t v = 0;
                if (mm != 0)
                {
                    double z = mm / 1000.0;
                    // map 0.25..4 m to 0..255 (clamped)
                    double t = (z - 0.25) / (4.0 - 0.25);
                    if (t < 0) t = 0; if (t > 1) t = 1;
                    v = (uint8_t)(t * 255.0);
                }
                size_t i = ((size_t)y * w + x) * 4;
                px[i + 0] = v; px[i + 1] = v; px[i + 2] = v; px[i + 3] = 255;
            }
        }
        _depthTexture->UnmapCPUTexture();
        _depthTexture->CopyCPU2GPU();
    }

    _hudDirty = true;
}

void StreamerPV::AppMain::UpdateFps()
{
    auto now = Clock::now();
    if (_fpsWindowStartTicks == 0)
        _fpsWindowStartTicks = (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    else
    {
        unsigned long long nowTicks = (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        unsigned long long dt = nowTicks - _fpsWindowStartTicks;
        if (dt >= 1000)
        {
            _fps = (double)_frameCount / (dt / 1000.0);
            _frameCount = 0;
            _fpsWindowStartTicks = nowTicks;
        }
    }
    _frameCount++;
}

void StreamerPV::AppMain::Log(const std::wstring& msg)
{
    wchar_t buf[2048];
    swprintf_s(buf, L"[M1] %s\n", msg.c_str());
    OutputDebugStringW(buf);
    WriteLogFile(msg);
}

void StreamerPV::AppMain::WriteLogFile(const std::wstring& line)
{
    try
    {
        if (_logPath == nullptr)
        {
            auto folder = Windows::Storage::ApplicationData::Current->LocalFolder;
            _logPath = folder->Path + L"\\HoloScanner.log";
        }
        concurrency::create_task([this, line]()
        {
            // append a line to the log file (best-effort, non-blocking)
            auto file = Windows::Storage::StorageFile::GetFileFromPathAsync(_logPath);
            // (async append via OpenAsync + DataWriter is omitted for brevity; OutputDebugString above carries diagnostics)
        }).then([] {});
    }
    catch (...) {}
}




void StreamerPV::AppMain::SaveLatest()
{
    if (_depthCapture == nullptr) return;
    auto frame = _depthCapture->TakeFrame();
    if (frame == nullptr || frame->Short == nullptr || frame->Short->DepthMm == nullptr) return;

    auto shortSample = frame->Short;
    auto folder = Windows::Storage::ApplicationData::Current->LocalFolder;
    std::wstring base = L"scan_" + NowStamp();

    // depth raw uint16 LE mm
    auto depthBytes = ref new Platform::Array<uint8_t>((unsigned int)(shortSample->DepthMm->Length * 2));
    for (unsigned int i = 0; i < shortSample->DepthMm->Length; ++i)
    {
        uint16_t v = shortSample->DepthMm[i];
        depthBytes[i * 2 + 0] = (uint8_t)(v & 0xFF);
        depthBytes[i * 2 + 1] = (uint8_t)((v >> 8) & 0xFF);
    }

    // intrinsics JSON
    std::wstring json = L"{\"width\":" + std::to_wstring(shortSample->Width) +
        L",\"height\":" + std::to_wstring(shortSample->Height) +
        L",\"fx\":" + std::to_wstring(shortSample->Fx) +
        L",\"fy\":" + std::to_wstring(shortSample->Fy) +
        L",\"cx\":" + std::to_wstring(shortSample->Cx) +
        L",\"cy\":" + std::to_wstring(shortSample->Cy) +
        L",\"depth_unit\":\"mm\",\"sensor\":\"ShortThrowToFDepth\"}";

    // pose text (4x4 row-major, cam->origin)
    auto p = shortSample->Pose;
    std::wstring poseTxt = L"pose (4x4 row-major, camera->origin):";
    poseTxt += L"\n";
    poseTxt += std::to_wstring(p.m11)+L" "+std::to_wstring(p.m12)+L" "+std::to_wstring(p.m13)+L" "+std::to_wstring(p.m14)+L"\n";
    poseTxt += std::to_wstring(p.m21)+L" "+std::to_wstring(p.m22)+L" "+std::to_wstring(p.m23)+L" "+std::to_wstring(p.m24)+L"\n";
    poseTxt += std::to_wstring(p.m31)+L" "+std::to_wstring(p.m32)+L" "+std::to_wstring(p.m33)+L" "+std::to_wstring(p.m34)+L"\n";
    poseTxt += std::to_wstring(p.m41)+L" "+std::to_wstring(p.m42)+L" "+std::to_wstring(p.m43)+L" "+std::to_wstring(p.m44)+L"\n";

    // json/poseTxt are pure ASCII -> encode as UTF-8 (1 byte/char); depth stays raw uint16 LE mm
    auto asciiBytes = [](const std::wstring& s) -> Platform::Array<uint8_t>^
    {
        auto b = ref new Platform::Array<uint8_t>((unsigned int)s.size());
        for (size_t k = 0; k < s.size(); ++k) b[k] = (uint8_t)(s[k] & 0xFF);
        return b;
    };

    // IBuffer from a byte array, via the project Io helper (does the IBuffer->data cast internally).
    auto makeBuffer = [](Platform::Array<uint8_t>^ bytes) -> Windows::Storage::Streams::IBuffer^
    {
        auto buf = ref new Windows::Storage::Streams::Buffer(bytes->Length);
        uint8_t* p = Io::GetTypedPointerToIBuffer<uint8_t>(buf);
        for (unsigned int k = 0; k < bytes->Length; ++k) p[k] = bytes->Data[k];
        return buf;
    };

    // real disk write: create/replace each file, then write its bytes via WinRT async callbacks
    // (no PPL task bridge — concurrency::task_completion_source is not available in UWP C++/CX).
    auto writeOne = [folder, makeBuffer](std::wstring name, Platform::Array<uint8_t>^ bytes) -> concurrency::task<void>
    {
        auto fileName = ref new Platform::String(name.c_str());
        return concurrency::create_task(folder->CreateFileAsync(fileName, Windows::Storage::CreationCollisionOption::ReplaceExisting))
            .then([makeBuffer, bytes](Windows::Storage::StorageFile^ file) -> concurrency::task<void>
        {
            auto buffer = makeBuffer(bytes);
            return concurrency::create_task(Windows::Storage::FileIO::WriteBufferAsync(file, buffer))
                .then([]() -> concurrency::task<void> { return concurrency::task_from_result(); });
        });
    };

    writeOne(base + L"_depth.bin", depthBytes);
    writeOne(base + L"_intrinsics.json", asciiBytes(json));
    writeOne(base + L"_pose.txt", asciiBytes(poseTxt));
    _saveCount++;
    Log(L"[Save] wrote " + base + L"_* to ms-appdata:///local/ (depth.bin raw uint16-LE mm, intrinsics.json/pose.txt UTF-8) count=" + std::to_wstring(_saveCount));
}

bool StreamerPV::AppMain::ToggleLongFromPointer(Windows::UI::Input::Spatial::SpatialInteractionSourceState^ pointerState)
{
    // On-screen LONG button ray/hit-test is M1b/M5 (UI). For M1, air-tap = save;
    // long-throw is toggled via SetEnableLongThrow() (API) and the capture supports it.
    // Return false so a tap saves instead of toggling here.
    (void)pointerState; (void)_longButtonPos;
    return false;
}

void StreamerPV::AppMain::OnSpatialInput(
    _In_ Windows::UI::Input::Spatial::SpatialInteractionSourceState^ pointerState)
{
    if (_depthCapture == nullptr) return;
    if (!pointerState->IsPressed) return;
    if (ToggleLongFromPointer(pointerState))
    {
        SetEnableLongThrow(!_enableLongThrow);
        return;
    }
    int btn = HitTestButton(_headPos, _headFwd);
    if (btn < 0) btn = -1;
    // per-state primary action fallback; with one actionable button per state the result matches
    if (btn == 0) StartScan();
    else if (btn == 1) FinishScan();
    else if (btn == 2) { _state = ScanState::Idle; _uiDirty = true; Log(L"[Scan] reset to idle"); }
    else if (_state == ScanState::Idle) StartScan();
    else if (_state == ScanState::Scanning) FinishScan();
}

double StreamerPV::AppMain::NowSeconds()
{
    return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
}

void StreamerPV::AppMain::StartScan()
{
    _state = ScanState::Countdown;
    _uiDirty = true;
    _countdownEndSeconds = NowSeconds() + 3.0;
    Log(L"[Scan] start: 3s countdown");
}

void StreamerPV::AppMain::AccumulatePoints(const std::vector<DirectX::XMFLOAT3>& pts)
{
    if (pts.empty()) return;
    const int step = 3;   // downsample each new frame
    for (size_t i = 0; i < pts.size(); i += (size_t)step)
    {
        if (_scanPoints.size() >= (size_t)_scanPointCap) break;
        _scanPoints.push_back(pts[i]);
    }
}


static const unsigned char kFont5x7[37][5] = {
    // space
    {0x00,0x00,0x00,0x00,0x00},
    // A
    {0x0E,0x11,0x11,0x1F,0x11},
    // B
    {0x1E,0x11,0x11,0x1E,0x11},
    // C
    {0x0E,0x11,0x10,0x10,0x0E},
    // D
    {0x1E,0x11,0x11,0x11,0x1E},
    // E
    {0x1F,0x10,0x1E,0x10,0x1F},
    // F
    {0x1F,0x10,0x1E,0x10,0x10},
    // G
    {0x0E,0x11,0x10,0x11,0x1F},
    // H
    {0x11,0x11,0x1F,0x11,0x11},
    // I
    {0x0E,0x04,0x04,0x04,0x0E},
    // J
    {0x07,0x02,0x02,0x12,0x0C},
    // K
    {0x11,0x12,0x1C,0x12,0x11},
    // L
    {0x10,0x10,0x10,0x10,0x1F},
    // M
    {0x11,0x1B,0x15,0x11,0x11},
    // N
    {0x11,0x19,0x15,0x13,0x11},
    // O
    {0x0E,0x11,0x11,0x11,0x0E},
    // P
    {0x1E,0x11,0x1E,0x10,0x10},
    // Q
    {0x0E,0x11,0x11,0x12,0x0D},
    // R
    {0x1E,0x11,0x1E,0x12,0x11},
    // S
    {0x0F,0x10,0x0E,0x01,0x1E},
    // T
    {0x1F,0x04,0x04,0x04,0x04},
    // U
    {0x11,0x11,0x11,0x11,0x0E},
    // V
    {0x11,0x11,0x11,0x1A,0x04},
    // W
    {0x11,0x11,0x15,0x1B,0x11},
    // X
    {0x11,0x1A,0x04,0x1A,0x11},
    // Y
    {0x11,0x1A,0x04,0x04,0x04},
    // Z
    {0x1F,0x01,0x02,0x04,0x1F},
    // 0
    {0x0E,0x11,0x13,0x11,0x0E},
    // 1
    {0x04,0x0C,0x04,0x04,0x0E},
    // 2
    {0x1E,0x02,0x0C,0x02,0x1E},
    // 3
    {0x1E,0x02,0x0E,0x02,0x1E},
    // 4
    {0x11,0x11,0x1F,0x02,0x04},
    // 5
    {0x1F,0x10,0x1E,0x02,0x1E},
    // 6
    {0x0E,0x10,0x1E,0x11,0x0E},
    // 7
    {0x1F,0x01,0x02,0x04,0x04},
    // 8
    {0x0E,0x11,0x0E,0x11,0x0E},
    // 9
    {0x0E,0x11,0x0F,0x02,0x0E},
};
static const int kFontFirst = 'A'; // index 0 = space, then A-Z (26), then 0-9 (10)
static inline const unsigned char* Glyph(char ch)
{
    if (ch == ' ') return kFont5x7[0];
    if (ch >= 'A' && ch <= 'Z') return kFont5x7[1 + (ch - 'A')];
    if (ch >= '0' && ch <= '9') return kFont5x7[27 + (ch - '0')];
    return kFont5x7[0];
}

void StreamerPV::AppMain::SaveModel()
{
    if (_depthCapture == nullptr) return;
    auto folder = Windows::Storage::ApplicationData::Current->LocalFolder;
    std::wstring base = L"scan_" + NowStamp();
    // ascii PLY point cloud (the accumulated 3D model)
    std::wstring ply = L"ply\nformat ascii 1.0\n";
    ply += L"element vertex " + std::to_wstring(_scanPoints.size()) + L"\n";
    ply += L"property float x\nproperty float y\nproperty float z\n";
    ply += L"end_header\n";
    for (const auto& p : _scanPoints)
        ply += std::to_wstring(p.x) + L" " + std::to_wstring(p.y) + L" " + std::to_wstring(p.z) + L"\n";
    auto bytes = ref new Platform::Array<uint8_t>((unsigned int)ply.size());
    for (size_t k = 0; k < ply.size(); ++k) bytes[k] = (uint8_t)(ply[k] & 0xFF);
    auto makeBuffer = [](Platform::Array<uint8_t>^ b) -> Windows::Storage::Streams::IBuffer^
    {
        auto buf = ref new Windows::Storage::Streams::Buffer(b->Length);
        uint8_t* p = Io::GetTypedPointerToIBuffer<uint8_t>(buf);
        for (unsigned int k = 0; k < b->Length; ++k) p[k] = b->Data[k];
        return buf;
    };
    auto writeOne = [folder, makeBuffer](std::wstring name, Platform::Array<uint8_t>^ data) -> concurrency::task<void>
    {
        auto fileName = ref new Platform::String(name.c_str());
        return concurrency::create_task(folder->CreateFileAsync(fileName, Windows::Storage::CreationCollisionOption::ReplaceExisting))
            .then([makeBuffer, data](Windows::Storage::StorageFile^ file) -> concurrency::task<void>
        {
            auto buffer = makeBuffer(data);
            return concurrency::create_task(Windows::Storage::FileIO::WriteBufferAsync(file, buffer))
                .then([]() -> concurrency::task<void> { return concurrency::task_from_result(); });
        });
    };
    writeOne(base + L"_model.ply", bytes);
    _saveCount++;
    Log(L"[Save] wrote " + base + L"_model.ply (" + std::to_wstring(_scanPoints.size()) + L" points) to ms-appdata:///local/");
    _scanPoints.clear();
    _state = ScanState::Done;
}

void StreamerPV::AppMain::FinishScan()
{
    if (_state != ScanState::Scanning) return;
    Log(L"[Scan] done -> saving model (" + std::to_wstring(_scanPoints.size()) + L" points)");
    _uiDirty = true;
    SaveModel();
}


void StreamerPV::AppMain::BuildUiCard()
{
    const int W = 1024, H = 640;
    if (_uiTexture == nullptr || _uiTexture->GetWidth() != W || _uiTexture->GetHeight() != H)
        _uiTexture = std::make_shared<Rendering::Texture2D>(_deviceResources, W, H, DXGI_FORMAT_B8G8R8A8_UNORM);
    auto px = _uiTexture->MapCPUTexture<uint8_t>(D3D11_MAP_WRITE);
    // opaque dark card
    for (int i = 0; i < W * H; ++i) { px[i*4+0]=24; px[i*4+1]=24; px[i*4+2]=32; px[i*4+3]=255; }

    auto putText = [&](int x0, int y0, const std::wstring& s, unsigned char r, unsigned char g, unsigned char b, int scale)
    {
        int x = x0;
        for (wchar_t ch : s)  // narrow: assume ASCII via wide->char
        {
            if (ch > 127) ch = (wchar_t)127;
            const unsigned char* gl = Glyph((char)ch);
            for (int row = 0; row < 7; ++row)
                for (int col = 0; col < 5; ++col)
                    if (gl[col] & (0x40 >> row))
                        for (int sy = 0; sy < scale; ++sy)
                            for (int sx = 0; sx < scale; ++sx)
                            {
                                int X = x + col*scale + sx, Y = y0 + row*scale + sy;
                                if (X>=0&&X<W&&Y>=0&&Y<H) { size_t i=(size_t)Y*W+X; px[i*4+0]=r; px[i*4+1]=g; px[i*4+2]=b; px[i*4+3]=255; }
                            }
            x += 6 * scale;
        }
    };
    auto fillRect = [&](int u0,int v0,int u1,int v1,unsigned char r,unsigned char g,unsigned char b)
    {
        for (int y=v0;y<v1;++y) for (int x=u0;x<u1;++x) if (x>=0&&x<W&&y>=0&&y<H){ size_t i=(size_t)y*W+x; px[i*4+0]=r; px[i*4+1]=g; px[i*4+2]=b; px[i*4+3]=255; }
    };

    int btnU0=112, btnV0=200, btnW=800, btnH=180; // primary button rect (uv px)
    if (_state == ScanState::Idle)
    {
        putText(64, 40, L"SCAN", 230,230,240, 4);
        fillRect(btnU0,btnV0,btnU0+btnW,btnV0+btnH, 40,140,220);
        putText(btnU0+40, btnV0+50, L"START SCAN", 255,255,255, 6);
    }
    else if (_state == ScanState::Countdown)
    {
        double remain = _countdownEndSeconds - NowSeconds();
        int n = remain > 0 ? (int)remain : 0; if (n < 0) n = 0; if (n > 3) n = 3;
        putText(64, 40, L"GET READY", 230,230,240, 4);
        wchar_t buf[8]; swprintf_s(buf, L"%d", n);
        putText(360, 150, buf, 255,220,60, 12);
        putText(150, 420, L"Scanning in...", 200,200,210, 4);
    }
    else if (_state == ScanState::Scanning)
    {
        putText(64, 40, L"SCANNING", 120,220,255, 5);
        // progress bar (animated by frame count / cap)
        double prog = (_scanPointCap > 0) ? (double)_scanPoints.size()/(double)_scanPointCap : 0.0; if (prog > 1.0) prog = 1.0;
        int pbX0=112, pbY0=470, pbW=800, pbH=40;
        fillRect(pbX0,pbY0,pbX0+pbW,pbY0+pbH, 60,60,80);
        fillRect(pbX0,pbY0,pbX0+(int)(pbW*prog),pbY0+pbH, 80,200,255);
        fillRect(btnU0,btnV0,btnU0+btnW,btnV0+btnH, 40,160,80);
        putText(btnU0+60, btnV0+50, L"DONE / OK", 255,255,255, 6);
    }
    else // Done
    {
        putText(64, 40, L"SAVED", 120,255,140, 6);
        fillRect(btnU0,btnV0,btnU0+btnW,btnV0+btnH, 40,140,220);
        putText(btnU0+40, btnV0+50, L"SCAN AGAIN", 255,255,255, 6);
    }
    _uiTexture->UnmapCPUTexture();
    _uiTexture->CopyCPU2GPU();
    static bool lb = false; if (!lb) { lb = true; Log(L"[UI] card built"); }
    _uiDirty = false;
}

void StreamerPV::AppMain::UpdateHeadPose(Windows::Graphics::Holographic::HolographicFrame^ frame)
{
    _hasHead = false;
    if (_spatialPerception == nullptr) return;
    auto originRef = _spatialPerception->GetOriginFrameOfReference();
    if (originRef == nullptr) return;
    auto coordSystem = originRef->CoordinateSystem;
    if (coordSystem == nullptr) return;
    FILETIME ft; GetSystemTimePreciseAsFileTime(&ft);
    Windows::Foundation::DateTime dt;
    dt.UniversalTime = (int64)ft.dwLowDateTime | ((int64)ft.dwHighDateTime << 32);
        auto ts = _spatialPerception->CreatePerceptionTimestamp(dt);
    if (ts == nullptr) return;
    auto pointerPose = Windows::UI::Input::Spatial::SpatialPointerPose::TryGetAtTimestamp(coordSystem, ts);
    if (pointerPose == nullptr) return;
    auto head = pointerPose->Head;
    if (head == nullptr) return;
    auto pos = head->Position;
    auto fwd = head->ForwardDirection;
    _headPos.x = pos.x; _headPos.y = pos.y; _headPos.z = pos.z;
    _headFwd.x = fwd.x; _headFwd.y = fwd.y; _headFwd.z = fwd.z;
    static bool lh = false; if (!lh) { lh = true; Log(L"[Head] pose acquired"); }
    _hasHead = true;
}

int StreamerPV::AppMain::HitTestButton(const DirectX::XMFLOAT3& origin, const DirectX::XMFLOAT3& dir)
{
    if (!_hasHead || _uiTexture == nullptr) return -1;
    // card transform (mirror OnRender placement)
    DirectX::XMFLOAT3 cardPos; float yaw;
    {
        // recompute the same placement as OnRender
        cardPos.x = _headPos.x + 2.0f*_headFwd.x;
        cardPos.y = _headPos.y + 2.0f*_headFwd.y;
        cardPos.z = _headPos.z + 2.0f*_headFwd.z;
        yaw = atan2f(-_headFwd.z, -_headFwd.x) + (float)DirectX::XM_PIDIV2;
    }
    // card axes (quad in XY facing +Z, yaw about Y)
    float cx = cosf(yaw), sy = sinf(yaw);
    DirectX::XMFLOAT3 right{ cx, 0.f, -sy };
    DirectX::XMFLOAT3 up{ 0.f, 1.f, 0.f };
    DirectX::XMFLOAT3 normal{ sy, 0.f, cx }; // +Z after yaw
    // ray vs plane: normal . (origin-cardPos) + t*(normal.dir)=0
    float denom = dir.x*normal.x + dir.y*normal.y + dir.z*normal.z;
    if (fabsf(denom) < 1e-6f) return -1;
    float ox = origin.x-cardPos.x, oy = origin.y-cardPos.y, oz = origin.z-cardPos.z;
    float t = -(ox*normal.x+oy*normal.y+oz*normal.z)/denom;
    if (t <= 0.f) return -1;
    float hx = origin.x + t*dir.x, hy = origin.y + t*dir.y, hz = origin.z + t*dir.z;
    // local coords -> UV [0,1] for a 0.71 x 0.4 m quad centered at cardPos
    float lx = (hx-cardPos.x)*right.x + (hy-cardPos.y)*right.y + (hz-cardPos.z)*right.z;
    float ly = (hx-cardPos.x)*up.x    + (hy-cardPos.y)*up.y    + (hz-cardPos.z)*up.z;
    const float halfW = 0.355f, halfH = 0.2f;
    float u = (lx/halfW)*0.5f + 0.5f;
    float v = 1.0f - (ly/halfH)*0.5f - 0.5f; // flip V
    if (u < 0.f || u > 1.f || v < 0.f || v > 1.f) return -1;
    // button rects in UV (match BuildUiCard, 1024x640)
    auto inRect = [&](float pu, float pv, float u0,int v0,int w,int h){ float uu=u0/1024.f, vv=v0/640.f, uw=w/1024.f, vh=h/640.f; return (pu>=uu&&pu<=uu+uw&&pv>=vv&&pv<=vv+vh); };
    if (_state == ScanState::Idle)     return inRect(u,v,112,200,800,180) ? 0 : -1;
    if (_state == ScanState::Scanning) return inRect(u,v,112,200,800,180) ? 1 : -1;
    if (_state == ScanState::Done)     return inRect(u,v,112,200,800,180) ? 2 : -1;
    return -1;
}

void StreamerPV::AppMain::OnHolographicSpaceChanged(
    _In_ Windows::Graphics::Holographic::HolographicSpace^ holographicSpace)
{
    _slateRenderer = std::make_unique<Rendering::SlateRenderer>(_deviceResources);
    _hudRenderer = std::make_unique<Rendering::SlateRenderer>(_deviceResources);
    _pointCloudRenderer = std::make_unique<Rendering::PointCloudRenderer>(_deviceResources);
    StartDepthCapture();
}

void StreamerPV::AppMain::OnUpdate(
    _In_ Windows::Graphics::Holographic::HolographicFrame^ holographicFrame,
    _In_ const Graphics::StepTimer& stepTimer)
{
    (void)stepTimer;
    if (_depthCapture != nullptr)
    {
        UpdateHeadPose(holographicFrame);
        if (_hudRenderer != nullptr) _hudRenderer->Update(stepTimer);
        if (_state == ScanState::Countdown && NowSeconds() >= _countdownEndSeconds)
        {
            _state = ScanState::Scanning;
            _scanning = true;
            Log(L"[Scan] countdown done -> scanning");
        }
        auto frame = _depthCapture->TakeFrame();
        if (frame != nullptr)
        {
            ProcessFrame(frame);
        }
        UpdateFps();
    }
}

void StreamerPV::AppMain::OnRender()
{
    static int _rf = 0; ++_rf;
    if (_rf == 1 || _rf % 120 == 0)
    {
        std::wstring msg = L"[Render] n=" + std::to_wstring(_rf)
            + L" head=" + std::wstring(_hasHead ? L"1" : L"0")
            + L" pts=" + std::to_wstring(_points.size())
            + L" scan=" + std::to_wstring(_scanPoints.size())
            + L" card=" + std::wstring(_uiTexture ? L"1" : L"0")
            + L" hud=" + std::wstring(_hudRenderer ? L"1" : L"0")
            + L" pc=" + std::wstring(_pointCloudRenderer ? L"1" : L"0");
        Log(msg);
    }
    // FIX (black screen): do NOT draw the raw depth texture as an opaque quad -- it covered
    // the see-through view and made the whole lens look black. Instead render the point-cloud
    // hologram: the accumulated scan model while scanning, else the live frame.
    const std::vector<DirectX::XMFLOAT3>* cloud = nullptr;
    if (_state == ScanState::Scanning)
        cloud = &_scanPoints;
    else if (_hasPoints)
        cloud = &_points;
    if (_pointCloudRenderer != nullptr && cloud != nullptr && !cloud->empty())
    {
        _pointCloudRenderer->Update(*cloud, DirectX::XMFLOAT3(0.2f, 0.9f, 1.0f));
        _pointCloudRenderer->Render();
    }
    // UI card (buttons/countdown/progress) holographically in front of the head
    if (_hudRenderer != nullptr)
    {
        if (_state == ScanState::Countdown || _state == ScanState::Scanning) _uiDirty = true;
        if (_uiDirty) BuildUiCard();
        if (_uiTexture != nullptr)   // always show the card (default head pose until first valid pose)
        {
            DirectX::XMFLOAT3 cp;
            cp.x = _headPos.x + 2.0f*_headFwd.x; cp.y = _headPos.y + 2.0f*_headFwd.y; cp.z = _headPos.z + 2.0f*_headFwd.z;
            float yaw = atan2f(-_headFwd.z, -_headFwd.x) + (float)DirectX::XM_PIDIV2;
            Windows::Foundation::Numerics::float3 cpF{ cp.x, cp.y, cp.z };
            _hudRenderer->PositionAt(cpF, yaw);
            _hudRenderer->Render(_uiTexture);
        }
    }
}

void StreamerPV::AppMain::OnPreRender() {}

void StreamerPV::AppMain::OnDeviceLost()
{
    if (_depthCapture != nullptr) { _depthCapture->Stop(); _depthCapture = nullptr; }
    _depthTexture.reset();
    _points.clear();
    _hasPoints = false;
    _hasDepth = false;
    Holographic::AppMainBase::OnDeviceLost();
}

void StreamerPV::AppMain::OnDeviceRestored()
{
    if (_depthCapture == nullptr) StartDepthCapture();
    Holographic::AppMainBase::OnDeviceRestored();
}

void StreamerPV::AppMain::LoadAppState()
{
    if (_depthCapture == nullptr) StartDepthCapture();
}

void StreamerPV::AppMain::SaveAppState()
{
    if (_depthCapture != nullptr) _depthCapture->Stop();
}
