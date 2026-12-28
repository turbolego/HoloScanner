// ShortThrowToFDepth / LongThrowToFDepth capture — HL1 x86 UWP (C++/CX), STANDALONE.
// Step 0: NO network / no PC streaming. Captures depth (+ IR reflectivity, optionally
// long-throw depth) from HL1 Research Mode and exposes frames locally for on-device
// processing (M1: depth image + point cloud; M3: fusion). Reuses HoloLensForCV (MIT).
// FPS is computed by the consumer (AppMain) from frame timestamps.
#pragma once
#include "pch.h"

namespace HoloLensForCV
{
    public ref class DepthSample sealed
    {
    public:
        property Platform::Array<uint16_t>^ DepthMm;   // w*h uint16 mm or raw IR (0 = invalid)
        property int Width;
        property int Height;
        property double Fx;
        property double Fy;
        property double Cx;
        property double Cy;
        property Windows::Foundation::Numerics::float4x4 Pose;
        property bool HasPose;
        property unsigned long long TimestampTicks;
        property int FrameId;
        property Platform::String^ PixelFormat;
    };

    public ref class CaptureFrame sealed
    {
    public:
        property DepthSample^ Short;
        property DepthSample^ Long;                     // null if disabled / no frame
        property Windows::Graphics::Imaging::SoftwareBitmap^ IrBitmap;
        property DepthSample^ Ir;
        property bool HasNewFrame;
    };

    public ref class ShortThrowToFDepthCapture sealed
    {
    public:
        ShortThrowToFDepthCapture(SpatialPerception^ spatialPerception);

        bool Start(bool enableLongThrow);   // enable short depth + short IR (+ long if toggled); log OS build
        void Stop();

        CaptureFrame^ TakeFrame();          // latest frame (null if none new); thread-safe
        bool IsStarted() { return _started; }

        property Platform::String^ LastOsBuild;
        property bool ResearchModeStarted;

    private:
        bool ReadFrame(HoloLensForCV::MediaFrameSourceGroup^ group, HoloLensForCV::SensorType type,
            DepthSample^ sample, int frameId);
        bool ReadIrFrame(HoloLensForCV::MediaFrameSourceGroup^ group, DepthSample^ ir);
        void DeriveIntrinsics(CameraIntrinsics^ intrinsics, double& fx, double& fy, double& cx, double& cy);
        void Log(const std::wstring& msg);
        void LogOsBuild();

        SpatialPerception^ _spatialPerception;
        HoloLensForCV::MediaFrameSourceGroup^ _group;
        bool _started;
        bool _enableLongThrow;
        int _frameId;
        std::mutex _stateLock;
        DepthSample^ _short;
        DepthSample^ _long;
        Windows::Graphics::Imaging::SoftwareBitmap^ _irBitmap;
        DepthSample^ _ir;
        bool _hasNew;
        int _lastShortId;
        unsigned long long _lastShortTicks = 0;
        unsigned long long _lastLongTicks = 0;
    };
}
