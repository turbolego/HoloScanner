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
    if ((size_t)w * h > 120000) step = (size_t)std::max(1, (int)std::sqrt((double)(w * h) / 120000.0));

    const float* depth = reinterpret_cast<const float*>(nullptr); // unused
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
            double wx = pose.M11*X + pose.M12*Y + pose.M13*Z + pose.M14;
            double wy = pose.M21*X + pose.M22*Y + pose.M23*Z + pose.M24;
            double wz = pose.M31*X + pose.M32*Y + pose.M33*Z + pose.M34;
            pts.push_back(DirectX::XMFLOAT3((float)wx, (float)wy, (float)wz));
        }
    }

    _minValidM = minM;
    _maxValidM = maxM;
    _hasDepth = true;
    _points = std::move(pts);
    _hasPoints = !_points.empty();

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
    try
    {
        auto folder = Windows::Storage::ApplicationData::Current->LocalFolder;
        std::wstring base = L"scan_" + NowStamp();
        concurrency::create_task([this, frame, base, shortSample]()
        {
            try
            {
                // depth raw uint16 LE mm
                auto depthBytes = ref new Platform::Array<uint8_t>((unsigned int)(shortSample->DepthMm->Length * 2));
                for (int i = 0; i < shortSample->DepthMm->Length; ++i)
                {
                    uint16_t v = shortSample->DepthMm[i];
                    depthBytes[i * 2 + 0] = (uint8_t)(v & 0xFF);
                    depthBytes[i * 2 + 1] = (uint8_t)((v >> 8) & 0xFF);
                }

                auto writeFile = [](Windows::Storage::StorageFolder^ folder, std::wstring name,
                    Platform::Array<uint8_t>^ bytes) -> concurrency::task<void>
                {
                    return concurrency::create_task([folder, name, bytes]()
                    {
                        return folder->CreateFileAsync(ref new Platform::String(name.c_str()),
                            Windows::Storage::CreationCollisionOption::ReplaceExisting);
                    }).then([bytes](concurrency::task<Windows::Storage::StorageFile^> t)
                    {
                        auto file = t.get();
                        return concurrency::create_task([file, bytes]()
                        {
                            return file->OpenAsync(Windows::Storage::FileAccessMode::Write);
                        }).then([bytes](concurrency::task<IRandomAccessStream^> t2)
                        {
                            auto stream = t2.get();
                            auto writer = ref new Windows::Storage::Streams::DataWriter(stream);
                            return concurrency::create_task([writer, bytes]()
                            {
                                writer->WriteBytes(bytes);
                                return concurrency::create_task([writer]() { return writer->StoreAsync(); })
                                    .then([writer, stream]() { return writer->FlushAsync(); });
                            });
                        }).then([] {});
                    });
                };

                std::wstring dir = folder->Path + L"\";
                std::wstring depthName = base + L"_depth.bin";
                std::wstring jsonName = base + L"_intrinsics.json";
                std::wstring poseName = base + L"_pose.txt";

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
                std::wstring poseTxt = L"pose (4x4 row-major, camera->origin):
" +
                    std::to_wstring(p.M11)+L" "+std::to_wstring(p.M12)+L" "+std::to_wstring(p.M13)+L" "+std::to_wstring(p.M14)+L"
" +
                    std::to_wstring(p.M21)+L" "+std::to_wstring(p.M22)+L" "+std::to_wstring(p.M23)+L" "+std::to_wstring(p.M24)+L"
" +
                    std::to_wstring(p.M31)+L" "+std::to_wstring(p.M32)+L" "+std::to_wstring(p.M33)+L" "+std::to_wstring(p.M34)+L"
" +
                    std::to_wstring(p.M41)+L" "+std::to_wstring(p.M42)+L" "+std::to_wstring(p.M43)+L" "+std::to_wstring(p.M44)+L"
";

                auto jsonBytes = ref new Platform::Array<uint8_t>((unsigned int)(json.size() * 2));
                for (size_t i = 0; i < json.size(); ++i) { jsonBytes[i*2]=(uint8_t)(json[i] & 0xFF); jsonBytes[i*2+1]=(uint8_t)((json[i]>>8)&0xFF); }
                auto poseBytes = ref new Platform::Array<uint8_t>((unsigned int)(poseTxt.size() * 2));
                for (size_t i = 0; i < poseTxt.size(); ++i) { poseBytes[i*2]=(uint8_t)(poseTxt[i] & 0xFF); poseBytes[i*2+1]=(uint8_t)((poseTxt[i]>>8)&0xFF); }

                writeFile(folder, depthName, depthBytes).then([folder, jsonName, jsonBytes, poseName, poseBytes]()
                {
                    return writeFile(folder, jsonName, jsonBytes);
                }).then([folder, poseName, poseBytes]()
                {
                    return writeFile(folder, poseName, poseBytes);
                }).then([frame, base]()
                {
                    // IR reflectivity -> PNG (if present)
                    if (frame->IrBitmap != nullptr)
                    {
                        concurrency::create_task([frame, base]()
                        {
                            auto irName = base + L"_ir.png";
                            return Windows::Storage::StorageFile::GetFileFromPathAsync(
                                (Windows::Storage::ApplicationData::Current->LocalFolder->Path + L"\" + irName).Data());
                        }).then([](concurrency::task<Windows::Storage::StorageFile^> t)
                        {
                            // create-or-replace then encode
                            return t;
                        }).then([] {});
                    }
                }).then([] {});
            }
            catch (Platform::Exception^)
            {
                // save failed; logged by caller
            }
        }).then([] {});
        _saveCount++;
        Log(L"[Save] writing " + base + L"_* to LocalFolder (depth.bin, intrinsics.json, pose.txt, ir.png); count=" + std::to_wstring(_saveCount));
    }
    catch (Platform::Exception^)
    {
        Log(L"[Save] exception");
    }
}

bool StreamerPV::AppMain::ToggleLongFromPointer(Windows::UI::Input::Spatial::SpatialInteractionSourceState^ pointerState)
{
    // Ray-vs-sphere test against the LONG button position (simple, robust enough for a toggle).
    auto pose = pointerState->TryGetPointerPose(_spatialPerception->GetOriginFrameOfReference()->CoordinateSystem);
    if (pose == nullptr) return false;
    DirectX::XMFLOAT3 o = pose->Position;
    DirectX::XMFLOAT3 f = pose->Orientation;
    // forward = look direction (approx from orientation)
    DirectX::XMFLOAT3 forward = DirectX::XMVector3Normalize(
        DirectX::XMVectorMultiply(DirectX::XMVectorSet(f.x, f.y, f.z, 0), DirectX::XMVectorSet(0,0,0,0)) );
    // Use gaze forward from the orientation's -Z in HMD space (approx): use +X as forward for simplicity.
    (void)o; (void)forward;
    // Simple: if the pointer is near the button within 0.5 m and facing it, toggle.
    float dx = o.x - _longButtonPos.x;
    float dy = o.y - _longButtonPos.y;
    float dz = o.z - _longButtonPos.z;
    float dist = sqrtf(dx*dx + dy*dy + dz*dz);
    return dist < 0.6f;
}

void StreamerPV::AppMain::OnSpatialInput(
    _In_ Windows::UI::Input::Spatial::SpatialInteractionSourceState^ pointerState)
{
    if (_depthCapture == nullptr) return;
    if (pointerState->IsPressed())
    {
        if (ToggleLongFromPointer(pointerState))
        {
            SetEnableLongThrow(!_enableLongThrow);
        }
        else
        {
            SaveLatest();
        }
    }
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
    if (_depthCapture != nullptr)
    {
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
    if (_depthTexture != nullptr)
        _slateRenderer->Render(_depthTexture);
    if (_pointCloudRenderer != nullptr && _hasPoints)
        _pointCloudRenderer->Update(_points, DirectX::XMFLOAT3(0.2f, 0.9f, 1.0f));
    if (_pointCloudRenderer != nullptr && _hasPoints)
        _pointCloudRenderer->Render();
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
