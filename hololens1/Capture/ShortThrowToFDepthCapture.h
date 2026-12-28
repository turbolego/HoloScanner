// ShortThrowToFDepth capture + streaming header — HL1 x86 UWP. See .cpp (NOT compiled/tested;
// UWP toolchain blocked — docs/HL1-TOOLCHAIN-BLOCKER.md). Real HoloLensForCV APIs, MIT/attribution preserved.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <wrl/client.h>

namespace HoloLensForCV
{
    public ref class SensorFrame;
    public ref class CameraIntrinsics;
    public ref class MediaFrameSourceGroup;

    public ref class ShortThrowToFDepthCapture sealed
    {
    public:
        ShortThrowToFDepthCapture(Platform::String^ receiverHost, uint16_t receiverPort,
                                  Windows::Perception::Spatial::SpatialPerception^ spatialPerception);
        ~ShortThrowToFDepthCapture();

        bool Start();                 // enable + start the ShortThrowToFDepth sensor group
        void Stop();                  // stop the group
        bool CaptureAndSend();        // acquire one frame -> receiver protocol -> transmit to Ubuntu receiver
        bool SendToReceiver(const std::vector<uint8_t>& wire);

    private:
        bool EncodeFrame(
            Windows::Graphics::Imaging::SoftwareBitmap^ bitmap,
            const CameraIntrinsics& intrinsics,
            const Windows::Foundation::Numerics::float4x4& frameToOrigin,
            const std::wstring& outPath,
            std::vector<uint8_t>& out);

        void Log(const std::wstring& msg);

        Platform::String^ _receiverHost;
        Windows::Perception::Spatial::SpatialPerception^ _spatialPerception;
        uint16_t _receiverPort;
        HoloLensForCV::MediaFrameSourceGroup^ _group;
        bool _started;
        uint64_t _lastTimestamp;
        bool _missingSensorLogged;
        int _failedFrameCount;
    };
}
