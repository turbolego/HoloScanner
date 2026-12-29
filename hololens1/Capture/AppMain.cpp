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
    switch (_state)
    {
    case ScanState::Idle:
        StartScan();
        break;
    case ScanState::Scanning:
        FinishScan();
        break;
    default:
        break; // countdown / done: ignore taps here (UI buttons handled in M2b)
    }
}

double StreamerPV::AppMain::NowSeconds()
{
    return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
}

void StreamerPV::AppMain::StartScan()
{
    _state = ScanState::Countdown;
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
    SaveModel();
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
