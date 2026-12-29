//*********************************************************
//
// HoloScanner HL1 — standalone scanner (M1). No network / no PC streaming.
// Captures depth (+ IR, optional long-throw) on-device; renders depth image + point cloud;
// logs diagnostics; saves raw depth/IR/intrinsics/pose to local storage (Device Portal).
// Step 0: removed the PC TCP stream. Reuses HoloLensForCV (MIT) + DirectXToolKit.
//
//*********************************************************
#pragma once
#include "ShortThrowToFDepthCapture.h"
#include "Rendering/PointCloudRenderer.h"
#include "Rendering/Texture2D.h"
#include <vector>

namespace StreamerPV
{
    class AppMain : public Holographic::AppMainBase
    {
    public:
        AppMain(const std::shared_ptr<Graphics::DeviceResources>& deviceResources);

        // IDeviceNotify
        virtual void OnDeviceLost() override;
        virtual void OnDeviceRestored() override;

        // IAppMain
        virtual void OnHolographicSpaceChanged(
            _In_ Windows::Graphics::Holographic::HolographicSpace^ holographicSpace) override;
        virtual void OnSpatialInput(
            _In_ Windows::UI::Input::Spatial::SpatialInteractionSourceState^ pointerState) override;
        virtual void OnUpdate(
            _In_ Windows::Graphics::Holographic::HolographicFrame^ holographicFrame,
            _In_ const Graphics::StepTimer& stepTimer) override;
        virtual void OnPreRender() override;
        virtual void OnRender() override;

        virtual void LoadAppState() override;
        virtual void SaveAppState() override;

        // Diagnostic toggle: enable long-throw depth alongside short-throw (M1 runs short-only;
        // long-throw must not block M1). Toggled by the on-screen LONG button (air tap).
        void SetEnableLongThrow(bool enable);

    private:
        void StartDepthCapture();
        void ProcessFrame(HoloLensForCV::CaptureFrame^ frame);   // compute min/max + point cloud + depth image
        void RenderDepthImage();
        void UpdateHud();
        void SaveLatest();                            // air tap: save raw depth/IR/intrinsics/pose to LocalFolder
        bool ToggleLongFromPointer(Windows::UI::Input::Spatial::SpatialInteractionSourceState^ pointerState);
        void Log(const std::wstring& msg);
        void WriteLogFile(const std::wstring& line);
        void UpdateFps();

        // capture
        HoloLensForCV::ShortThrowToFDepthCapture^ _depthCapture;
        bool _enableLongThrow;

        // rendering
        std::unique_ptr<Rendering::SlateRenderer> _slateRenderer;      // depth image hologram
        std::unique_ptr<Rendering::SlateRenderer> _hudRenderer;        // text hologram (min/max/FPS/mode/save hint)
        std::unique_ptr<Rendering::PointCloudRenderer> _pointCloudRenderer;
        Rendering::Texture2DPtr _depthTexture;                         // depth -> grayscale texture
        Rendering::Texture2DPtr _hudTexture;                           // HUD text texture
        std::vector<DirectX::XMFLOAT3> _points;                        // point cloud (meters, origin frame)
        double _minValidM = -1, _maxValidM = -1;
        bool _hasDepth = false, _hasPoints = false;

        // fps / logging / save
        int _frameCount = 0;
        unsigned long long _fpsWindowStartTicks = 0;
        double _fps = 0;
        Platform::String^ _logPath;
        unsigned int _saveCount = 0;
        unsigned long long _lastSaveTicks = 0;
        DirectX::XMFLOAT3 _longButtonPos;   // world pos of the LONG toggle button (for ray test)
        bool _hudDirty = true;

                // scan state machine (M2)
                enum class ScanState { Idle, Countdown, Scanning, Done };
                ScanState _state = ScanState::Idle;
                double _countdownEndSeconds = 0.0;
                std::vector<DirectX::XMFLOAT3> _scanPoints;   // accumulated model (meters, common frame)
                int _scanPointCap = 300000;
                bool _scanning = false;
                double NowSeconds();
                void StartScan();
                void FinishScan();
                void SaveModel();
                void AccumulatePoints(const std::vector<DirectX::XMFLOAT3>& pts);

                        // UI (M2): on-screen card with buttons/countdown/progress + gaze hit-test.
                        void UpdateHeadPose(Windows::Graphics::Holographic::HolographicFrame^ frame);
                        void BuildUiCard();
                        int HitTestButton(const DirectX::XMFLOAT3& origin, const DirectX::XMFLOAT3& dir);
                        Rendering::Texture2DPtr _uiTexture;   // opaque card texture (buttons/countdown/progress)
                        bool _uiDirty = true;
                        DirectX::XMFLOAT3 _headPos{ 0.f, 0.f, 0.f };
                        DirectX::XMFLOAT3 _headFwd{ 0.f, 0.f, -1.f };
                        bool _hasHead = false;
                    };
}
