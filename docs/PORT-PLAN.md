# Port plan — HoloScanner (HL2) → HoloLens 1 (x86)

Companion to `docs/MILESTONE-0-feasibility.md` and `docs/RESEARCH-R1-R4.md`.
Status: PC side implemented + synthetic-tested (this repo, `pc/`). Headset side
(HL1 x86) is specified below; building/running it needs the Windows HL1 toolchain
and a physical HoloLens 1 (see "Requirements").

## Architecture (target)
- **Headset (HL1 x86)**: Unity UWP x86 (IL2CPP, unsafe code) app that captures HL1
  Research Mode sensors via a C++ x86 layer (HoloLensForCV, MIT) and streams
  depth (short/long throw) + IR reflectivity + visible-light + calibration/pose to the
  PC over TCP; receives a point cloud for visualization. Replaces the HL2 ARM64
  `HL2UnityPlugin`; removes AHAT/hands/eye-gaze; eye-gaze → PC controls first.
- **PC (Windows 11, Python + Open3D, CPU first)**: TCP receiver → calibration
  correction → segmentation → frame averaging → TSDF fusion → hole repair → STL
  export (milestones 2–4). `pc/` has milestone-1 base (depth→points, ArUco probe).

## Headset side — what is rewritten vs reused
- Reuse (MIT): `microsoft/HoloLensForCV` (HL1 Research Mode sensor types:
  Short/LongThrowToFDepth + …Reflectivity, VisibleLight*, IMU, SpatialPerception for
  calibration), `ArUcoDetectionHoloLens-Unity` (ArUco on HL1 x86/HL2 ARM, MIT).
- Rewrite: the HL2 `HL2UnityPlugin` (ARM64/HL2 Research Mode) → HL1 x86 layer exposing
  the sensor types above to Unity; the Unity app build target ARM64→x86 IL2CPP, swap
  the plugin, replace eye-gaze with PC controls, drop hand/eye/AHAT, add ArUco/ChArUco.
- Reimplement (no-license refs): `mr_postprocess`, `HoloLensForCV-Unity`,
  `HoloLensDataAcquisition`, `HoloLens-Sensing` → see THIRD_PARTY.md.

## Milestone 1 — status (PC ingest done; headset capture blocked on device)
- PC (done, synthetic-tested): `pc/stream_receiver.py` + `pc/test_stream_e2e.py` — a
  "headset" client streams a planar depth frame (1.0 m) + intrinsics (and optional pose)
  over TCP; the receiver back-projects and writes a `.ply`. Verified: `PASS stream_e2e:
  19008 pts, z=1.0m` and `PASS stream_e2e_pose: 4800 pts`.
- Headset capture (blocked): "record one depth frame with calibration" needs the HL1 x86
  capture (HoloLensForCV sensor types + SpatialPerception calibration) streaming the same
  frame+calibration to the PC — requires the Windows HL1 toolchain (VS2017/2019, Win10
  SDK, Unity 2019.4/2018.4, x86 IL2CPP) + a physical HoloLens 1, neither available here.
  Per constraints, no device behavior is claimed tested; the capture plugin/app is not
  written (would risk guessing APIs without the toolchain). Provide/confirm the toolchain
  + a HL1 device (or that the build/capture runs on the user's side) to proceed.

## Toolchain / build (headset side) — needs Windows + HL1
- Unity 2019.4 LTS (fork 2019.4.22f1; fallback 2018.4 LTS), VS2017/2019, Windows 10
  SDK (legacy UWP/HL1), RS4+ device (17763.678), x86 IL2CPP + allow unsafe code,
  restricted capabilities (perceptionSensorsExperimental, spatialPerception, webcam,
  internetClient*), MRTK version compatible with Unity 2019.4 + x86 UWP, SharpDX 3.0.2
  if native D3D, CI windows-2022 with legacy HL1 SDK. (See RESEARCH-R1-R4 R4.)
- Build/run steps + pass/fail per milestone are in the milestone plan (MILESTONE-0 §7
  and the milestone docs); real depth/calibration requires a physical HoloLens 1
  (emulator = plumbing only, R3).

## Verified here vs pending
- Verified (synthetic, this Linux host): `pc/` depth→points (numpy) + pose + .ply, the
  ArUco probe logic (OpenCV 5 API), and the Milestone-1 TCP ingest (`pc/test_stream_e2e.py`
  all pass). open3d SIGILLs on this non-AVX host, hence the numpy core.
- Pending (needs Windows HL1 toolchain + HoloLens 1 device): HL1 x86 plugin/Unity
  build (R4), real ArUco IR-vs-visible-light test (R2), short/long-throw ranges
  (R1), and all device depth/calibration/fusion/STL results (R3).
