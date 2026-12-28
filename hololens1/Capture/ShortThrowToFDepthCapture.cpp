// ShortThrowToFDepth / LongThrowToFDepth capture — STANDALONE (no network). HL1 x86 UWP.
// HoloLensForCV (MIT) Research Mode sensors. Local frames only; on-device processing in
// AppMain (M1) / fusion (M3). Replaces the old PC-streaming path (Step 0). No FPS here;
// the consumer computes FPS from frame timestamps.
#include "pch.h"
#include "ShortThrowToFDepthCapture.h"

#include <chrono>
#include <string>
#include <vector>

namespace HoloLensForCV
{
    ShortThrowToFDepthCapture::ShortThrowToFDepthCapture(SpatialPerception^ spatialPerception)
        : _spatialPerception(spatialPerception), _group(nullptr), _started(false),
          _enableLongThrow(false), _frameId(0), _short(nullptr), _long(nullptr),
          _irBitmap(nullptr), _ir(nullptr), _hasNew(false), _lastShortId(-1)
    {
    }

    void ShortThrowToFDepthCapture::LogOsBuild()
    {
        try
        {
            auto osv = Windows::System::Profile::OperatingSystemVersionInformation::Current->OperatingSystemVersion;
            LastOsBuild = ref new Platform::String((std::to_wstring(osv.Major) + L"." + std::to_wstring(osv.Minor) +
                L"." + std::to_wstring(osv.Build) + L"." + std::to_wstring(osv.Revision)).c_str());
            std::wstring msg = L"OS build: " + LastOsBuild->Data() +
                L" (major=" + std::to_wstring(osv.Major) +
                L" minor=" + std::to_wstring(osv.Minor) +
                L" build=" + std::to_wstring(osv.Build) + L")";
            Log(msg);
            Log(L"Target HL1 OS build = 10.0.14393; Research Mode needs perceptionSensorsExperimental + OS >= 14393.");
        }
        catch (Platform::Exception^)
        {
            Log(L"Failed to read OS build");
        }
    }

    bool ShortThrowToFDepthCapture::Start(bool enableLongThrow)
    {
        _enableLongThrow = enableLongThrow;
        try
        {
            LogOsBuild();
            _group = ref new HoloLensForCV::MediaFrameSourceGroup(
                HoloLensForCV::MediaFrameSourceGroupType::HoloLensResearchModeSensors,
                _spatialPerception,
                nullptr);
            _group->Enable(HoloLensForCV::SensorType::ShortThrowToFDepth);
            _group->Enable(HoloLensForCV::SensorType::ShortThrowToFReflectivity);
            if (_enableLongThrow)
                _group->Enable(HoloLensForCV::SensorType::LongThrowToFDepth);

            concurrency::create_task(_group->StartAsync()).then(
                [this](concurrency::task<void> t)
                {
                    try
                    {
                        t.get();
                        _started = true;
                        ResearchModeStarted = true;
                        std::wstring msg = L"Research Mode sensor group started (short depth + IR" +
                            (_enableLongThrow ? L" + long depth" : L"") + L")";
                        Log(msg);
                    }
                    catch (Platform::Exception^)
                    {
                        _started = false;
                        ResearchModeStarted = false;
                        Log(L"Failed to start Research Mode group (Research Mode off or OS < 14393?)");
                    }
                });
            return true;
        }
        catch (Platform::Exception^)
        {
            Log(L"Start exception");
            return false;
        }
    }

    void ShortThrowToFDepthCapture::Stop()
    {
        if (_group != nullptr)
        {
            try { concurrency::create_task(_group->StopAsync()); } catch (...) {}
        }
        _started = false;
        ResearchModeStarted = false;
    }

    void ShortThrowToFDepthCapture::DeriveIntrinsics(CameraIntrinsics^ intrinsics,
        double& fx, double& fy, double& cx, double& cy)
    {
        fx = fy = cx = cy = 0;
        if (intrinsics == nullptr) return;
        Windows::Foundation::Point xy0, xy1;
        Windows::Foundation::Point uv0(0.0f, 0.0f);
        Windows::Foundation::Point uv1((float)(intrinsics->ImageWidth - 1), (float)(intrinsics->ImageHeight - 1));
        if (intrinsics->MapImagePointToCameraUnitPlane(uv0, &xy0) &&
            intrinsics->MapImagePointToCameraUnitPlane(uv1, &xy1) &&
            (xy1.X != xy0.X) && (xy1.Y != xy0.Y))
        {
            fx = (double)(intrinsics->ImageWidth - 1) / (double)(xy1.X - xy0.X);
            fy = (double)(intrinsics->ImageHeight - 1) / (double)(xy1.Y - xy0.Y);
            cx = -fx * (double)xy0.X;
            cy = -fy * (double)xy0.Y;
        }
    }

    bool ShortThrowToFDepthCapture::ReadFrame(HoloLensForCV::MediaFrameSourceGroup^ group,
        HoloLensForCV::SensorType type, DepthSample^ sample, int frameId)
    {
        if (sample == nullptr) return false;
        auto frame = group->GetLatestSensorFrame(type);
        if (frame == nullptr || frame->SoftwareBitmap == nullptr) return false;

        auto bitmap = frame->SoftwareBitmap;
        int w = bitmap->PixelWidth, h = bitmap->PixelHeight;
        if (w <= 0 || h <= 0) return false;

        auto bitmapBuffer = bitmap->LockBuffer(Windows::Graphics::Imaging::BitmapBufferAccessMode::Read);
        uint32_t byteLength = 0;
        uint8_t* data = Io::GetTypedPointerToMemoryBuffer<uint8_t>(bitmapBuffer->CreateReference(), byteLength);
        uint32_t expected = (uint32_t)w * h * 2;   // assume 16-bit (mm)

        sample->Width = w;
        sample->Height = h;
        sample->PixelFormat = ref new Platform::String(bitmap->PixelFormat.ToString()->Data());
        sample->FrameId = frameId;
        sample->TimestampTicks = frame->Timestamp.UniversalTime;

        auto arr = ref new Platform::Array<uint16_t>((unsigned int)(w * h));
        if (data != nullptr && byteLength >= expected)
        {
            for (int i = 0; i < w * h; ++i)
                arr[i] = (uint16_t)(data[2 * i] | (data[2 * i + 1] << 8));
        }
        else if (data != nullptr && byteLength >= (uint32_t)w * h)
        {
            for (int i = 0; i < w * h; ++i)
                arr[i] = data[i];
        }
        sample->DepthMm = arr;

        DeriveIntrinsics(frame->SensorStreamingCameraIntrinsics, sample->Fx, sample->Fy, sample->Cx, sample->Cy);
        sample->Pose = frame->FrameToOrigin;
        sample->HasPose = true;
        return true;
    }

    bool ShortThrowToFDepthCapture::ReadIrFrame(HoloLensForCV::MediaFrameSourceGroup^ group, DepthSample^ ir)
    {
        if (ir == nullptr) return false;
        auto frame = group->GetLatestSensorFrame(HoloLensForCV::SensorType::ShortThrowToFReflectivity);
        if (frame == nullptr || frame->SoftwareBitmap == nullptr) return false;
        _irBitmap = frame->SoftwareBitmap;   // keep for PNG encode on save
        return ReadFrame(group, HoloLensForCV::SensorType::ShortThrowToFReflectivity, ir, _frameId);
    }

    CaptureFrame^ ShortThrowToFDepthCapture::TakeFrame()
    {
        if (!_started || _group == nullptr) return nullptr;

        bool newFrame = false;
        DepthSample^ shortNow = nullptr;
        DepthSample^ longNow = nullptr;

        {
            std::lock_guard<std::mutex> lock(_stateLock);

            if (_short == nullptr) _short = ref new DepthSample();
            if (_enableLongThrow && _long == nullptr) _long = ref new DepthSample();
            if (_ir == nullptr) _ir = ref new DepthSample();

            // Short throw (primary). Dedup by timestamp.
            auto sf = _group->GetLatestSensorFrame(HoloLensForCV::SensorType::ShortThrowToFDepth);
            if (sf != nullptr && sf->SoftwareBitmap != nullptr)
            {
                unsigned long long ts = sf->Timestamp.UniversalTime;
                if (ts != _lastShortTicks)
                {
                    if (ReadFrame(_group, HoloLensForCV::SensorType::ShortThrowToFDepth, _short, _frameId))
                    {
                        _lastShortTicks = ts;
                        _frameId++;
                        newFrame = true;
                    }
                }
            }

            // IR reflectivity (always refresh; kept as SoftwareBitmap for PNG encode on save).
            if (_irBitmap == nullptr || true)
            {
                if (ReadIrFrame(_group, _ir)) newFrame = true;
            }

            // Long throw (only when the diagnostic toggle is on).
            if (_enableLongThrow && _long != nullptr)
            {
                auto lf = _group->GetLatestSensorFrame(HoloLensForCV::SensorType::LongThrowToFDepth);
                if (lf != nullptr && lf->SoftwareBitmap != nullptr)
                {
                    unsigned long long ts = lf->Timestamp.UniversalTime;
                    if (ts != _lastLongTicks)
                    {
                        if (ReadFrame(_group, HoloLensForCV::SensorType::LongThrowToFDepth, _long, _frameId))
                        {
                            _lastLongTicks = ts;
                            _frameId++;
                            newFrame = true;
                        }
                    }
                }
            }

            if (!newFrame) return nullptr;

            frame = ref new CaptureFrame();
            frame->HasNewFrame = true;
            frame->Short = _short;
            frame->Long = (_enableLongThrow && _long != nullptr) ? _long : nullptr;
            frame->IrBitmap = _irBitmap;
            frame->Ir = _ir;
        }
        return frame;
    }

    void ShortThrowToFDepthCapture::Log(const std::wstring& msg)
    {
        wchar_t buf[1024];
        swprintf_s(buf, L"[DepthCapture] %s\n", msg.c_str());
        OutputDebugStringW(buf);
    }
}
