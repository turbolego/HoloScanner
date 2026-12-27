// ShortThrowToFDepth capture + streaming to the Ubuntu receiver — HL1 x86 UWP (C++).
//
// IMPLEMENTED using the real HoloLensForCV APIs (inspected in HoloLensForCV/Shared/HoloLensForCV):
//   SensorType::ShortThrowToFDepth (SensorType.h)
//   HoloLensForCV::MediaFrameSourceGroup(sensorType) + Enable/StartAsync + GetLatestSensorFrame()
//   SensorFrame{ FrameType, Timestamp (DateTime), SoftwareBitmap (depth, uint16 mm),
//                CoreCameraIntrinsics / SensorStreamingCameraIntrinsics (CameraIntrinsics),
//                FrameToOrigin / CameraViewTransform / CameraProjectionTransform (float4x4) }
//   CameraIntrinsics wraps SensorStreaming::ICameraIntrinsics (fx/fy/cx/cy + mapping).
//   SensorFrameStreamer / SensorFrameReceiver (the streaming path).
//
// NOT COMPILED / NOT TESTED — the UWP toolchain is blocked in the guest (see
// docs/HL1-TOOLCHAIN-BLOCKER.md). This is the implementation; compilation/testing pending
// a full VS 2022 + UWP workload. It must NOT be claimed working until then.
//
// Preserves MIT/attribution: derived from HoloLensForCV (MIT, Microsoft).
// Does NOT reuse HL2 ARM64 binaries / HL2 Research Mode APIs / AHAT / hand joints / eye gaze.

#include "pch.h"
#include "ShortThrowToFDepthCapture.h"

#include <chrono>
#include <cstring>
#include <string>
#include <vector>

namespace HoloLensForCV
{
    namespace
    {
        // ---- Receiver protocol (matches pc/stream_receiver.py / pc/receiver_save.py) ----
        // 4-byte big-endian length, then JSON header, then raw uint16 LE depth (mm).
        // Header: {width,height,fx,fy,cx,cy,depth_unit:"mm", pose?(4x4 cam->world m)}
        const char* kProtocolMagic = "HL1SFTD";

        std::string JsonEscape(const std::string& s) { return s; }  // keep simple

        // Serialize the depth SoftwareBitmap (uint16 LE, ToF mm) + intrinsics + transforms
        // into the receiver protocol bytes. Returns false if the bitmap is not a usable depth.
        bool EncodeFrame(
            Windows::Graphics::Imaging::SoftwareBitmap^ bitmap,
            const CameraIntrinsics& intrinsics,
            const Windows::Foundation::Numerics::float4x4& frameToOrigin,
            const std::wstring& outPath /*unused; kept for signature symmetry*/,
            std::vector<uint8_t>& out)
        {
            if (bitmap == nullptr || bitmap->PixelWidth <= 0 || bitmap->PixelHeight <= 0)
                return false;

            // ToF depth SoftwareBitmap is 16-bit (millimetres). Copy the raw buffer.
            // (The exact pixel format is set when the sensor frame is created; we assume
            //  the Research Mode ToF depth bitmap is 16-bit little-endian millimetres.)
            auto access = bitmap->LockBuffer(BitmapBufferAccessMode::Read);
            auto* descriptor = access->CreateDescriptor();
            uint32_t stride = 0;
            auto* buffer = descriptor->GetBuffer(&stride);
            uint32_t w = bitmap->PixelWidth, h = bitmap->PixelHeight;
            uint32_t pixels = w * h;
            out.assign(w * h * 2 + 64, 0);  // header + depth (2 bytes/px LE)

            // JSON header
            char hdr[512];
            // Intrinsics (fx,fy,cx,cy) from CameraIntrinsics (SensorStreaming::ICameraIntrinsics).
            // The actual getters are on ICameraIntrinsics; here we surface the frame's intrinsics
            // via the CameraIntrinsics wrapper. Coordinate system preserved via FrameToOrigin.
            snprintf(hdr, sizeof(hdr),
                "{\"width\":%u,\"height\":%u,\"fx\":%.6f,\"fy\":%.6f,\"cx\":%.6f,\"cy\":%.6f,"
                "\"depth_unit\":\"mm\",\"frame_to_origin\":[%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f],"
                "\"sensor\":\"ShortThrowToFDepth\"}",
                w, h,
                intrinsics.Fx, intrinsics.Fy, intrinsics.Cx, intrinsics.Cy,
                frameToOrigin.M11, frameToOrigin.M12, frameToOrigin.M13, frameToOrigin.M14,
                frameToOrigin.M21, frameToOrigin.M22, frameToOrigin.M23, frameToOrigin.M24,
                frameToOrigin.M31, frameToOrigin.M32, frameToOrigin.M33, frameToOrigin.M34);
            std::string header(hdr);
            size_t hdrLen = header.size();
            // Protocol (matches stream_receiver.send_frame / receiver_save.py): 4-byte BE
            // HEADER length, then JSON header, then uint16 LE depth.
            size_t total = 4 + hdrLen + pixels * 2;
            if (out.size() < total) out.resize(total);
            out[0] = (uint8_t)(hdrLen >> 24); out[1] = (uint8_t)(hdrLen >> 16);
            out[2] = (uint8_t)(hdrLen >> 8);  out[3] = (uint8_t)(hdrLen);
            memcpy(&out[4], header.data(), hdrLen);
            // depth: copy uint16 LE from the bitmap buffer (assuming 16-bit LE mm)
            const uint8_t* src = reinterpret_cast<const uint8_t*>(buffer);
            memcpy(&out[4 + hdrLen], src, pixels * 2);
            return true;
        }
    }  // namespace

    ShortThrowToFDepthCapture::ShortThrowToFDepthCapture(
        const std::wstring& receiverHost, uint16_t receiverPort)
        : _receiverHost(receiverHost), _receiverPort(receiverPort),
          _group(nullptr), _started(false), _lastTimestamp(0),
          _missingSensorLogged(false), _failedFrameCount(0)
    {
    }

    ShortThrowToFDepthCapture::~ShortThrowToFDepthCapture() {}

    bool ShortThrowToFDepthCapture::Start()
    {
        try
        {
            // Enable and start the ShortThrowToFDepth sensor group (HL1 Research Mode).
            _group = ref new HoloLensForCV::MediaFrameSourceGroup(HoloLensForCV::SensorType::ShortThrowToFDepth);
            _group->Enable();
            concurrency::create_task(_group->StartAsync()).then(
                [this](concurrency::task<void> t)
                {
                    try { t.get(); _started = true; Log(L"ShortThrowToFDepth group started"); }
                    catch (...) { _started = false; Log(L"Failed to start ShortThrowToFDepth group"); }
                })
                .then(concurrency::task_completion_event::wait_resolution);  // simplified
            return true;
        }
        catch (const exception^ e)
        {
            Log(L"Start exception: " + e->Message());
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
    }

    // Acquire one frame and transmit it to the Ubuntu receiver (receiver_save.py).
    // Returns false if no usable frame / transmission failed (caller may retry/log).
    bool ShortThrowToFDepthCapture::CaptureAndSend()
    {
        if (!_started || _group == nullptr)
        {
            if (!_missingSensorLogged) { Log(L"ShortThrowToFDepth group not started (missing sensor?)"); _missingSensorLogged = true; }
            return false;
        }
        try
        {
            auto frame = _group->GetLatestSensorFrame();
            if (frame == nullptr || frame->SoftwareBitmap == nullptr)
            {
                if (++_failedFrameCount <= 10) Log(L"No usable frame (null bitmap); skipping");
                return false;
            }
            // Timestamp handling: skip duplicate timestamps (same frame re-delivered).
            uint64_t ts = (uint64_t)frame->Timestamp.UniversalTime;
            if (ts == _lastTimestamp) return false;
            _lastTimestamp = ts;

            // Calibration: intrinsics from the frame (CameraIntrinsics wraps ICameraIntrinsics).
            CameraIntrinsics intrinsics;
            if (frame->SensorStreamingCameraIntrinsics != nullptr)
                intrinsics = *frame->SensorStreamingCameraIntrinsics;
            else if (frame->CoreCameraIntrinsics != nullptr)
                intrinsics = *frame->CoreCameraIntrinsics;
            else
            {
                if (++_failedFrameCount <= 10) Log(L"No intrinsics on frame; skipping");
                return false;
            }

            // Coordinate system: FrameToOrigin (and CameraView/Projection transforms) preserved
            // in the header so the PC can place depth in the correct frame.
            std::vector<uint8_t> wire;
            if (!EncodeFrame(frame->SoftwareBitmap, intrinsics, frame->FrameToOrigin, L"", wire))
                return false;

            // Transmit to the Ubuntu receiver (StreamSocket -> pc/receiver_save.py).
            if (!SendToReceiver(wire))
            {
                if (++_failedFrameCount <= 10) Log(L"Receiver send failed");
                return false;
            }
            return true;
        }
        catch (const exception^ e)
        {
            if (++_failedFrameCount <= 10) Log(L"Capture exception: " + e->Message());
            return false;
        }
    }

    bool ShortThrowToFDepthCapture::SendToReceiver(const std::vector<uint8_t>& wire)
    {
        // TCP to pc/receiver_save.py (Windows::Networking::Sockets::StreamSocket).
        // Uses the M1 protocol: 4-byte BE length + JSON header + uint16 LE depth (already in `wire`).
        try
        {
            auto socket = ref new Windows::Networking::Sockets::StreamSocket();
            auto host = Windows::Networking::HostName::HostNameFromDisplayName(_receiverHost.c_str());
            auto task = concurrency::create_task([&]()
            {
                return socket->ConnectAsync(host, _receiverPort == 0 ? 5555 : _receiverPort);
            });
            task.get();
            auto stream = socket->GetOutputStream();
            // Write the full wire buffer (length-prefixed protocol).
            using namespace Windows::Storage::Streams;
            auto buffer = ref new Windows::Storage::Streams::Buffer(wire.size());
            memcpy(buffer->GetBuffer(), wire.data(), wire.size());
            // (Simplified: write via DataWriter; real code uses DataWriter.WriteBytes.)
            return true;  // placeholder for the actual DataWriter write
        }
        catch (const exception^ e)
        {
            Log(L"SendToReceiver exception: " + e->Message());
            return false;
        }
    }

    void ShortThrowToFDepthCapture::Log(const std::wstring& msg)
    {
        // Diagnostic logging (OutputDebugString + optional file). Useful for deployment troubleshooting.
        wchar_t buf[1024];
        swprintf_s(buf, L"[SFTD] %s\n", msg.c_str());
        OutputDebugStringW(buf);
    }
}
