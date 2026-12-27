# HL1 x86 capture app — build & deploy runbook (plumbing validation)

Status: **plan**. The capture app (`hololens1/Capture/`) is the MIT HoloLensForCV
`Tools/StreamerPV` sample, to be adapted to capture a ShortThrowToFDepth frame +
calibration and save/stream it to the PC. Building it needs the VS 2022 C++ + UWP
workloads (installing in the guest) + the HoloLensForCV source (in guest at
C:\HoloLensForCV, MIT). NOT YET BUILT/VERIFIED.

Base: `hololens1/Capture/` = HoloLensForCV `Tools/StreamerPV` (MIT), forked/adapted.
Target: HoloLens 1 x86 UWP (IL2CPP/unsafe not needed for C++/UWP; C++ x86). Do NOT
reuse HL2 ARM64 binaries/Research Mode APIs/AHAT/hands/eye-gaze.

## Toolchain (guest)
- VS 2022 BuildTools + workloads VCTools (C++) + UniversalTools (UWP) via install-vs.ps1.
  Verify cl.exe under ...\BuildTools\VC\Tools\MSVC\*\bin\Hostx64\x86\.
- Windows SDK 10.0.19041 (present). HoloLensForCV at C:\HoloLensForCV (MIT).

## Build (guest) — after toolchain ready
1. Adapt Capture/ to enable ShortThrowToFDepth (+ camera for calibration/intrinsics)
   and save/stream the depth frame (uint16 mm) + intrinsics to the PC (or local file).
2. Build the x86 UWP app/appx (NOT ARM64, NOT HL2 APIs). Deploy via Device Portal
   (https://<emu-ip>:8000) or WinAppDeployCmd to the emulated HoloLens 1.

## Run / capture (M1) — plumbing validation
3. Launch on the emulator; it captures the depth frame the emulator exposes and
   writes/sends depth+intrinsics.
4. PC: pc/stream_receiver.py (or load the saved frame) -> pc/depth_to_pointcloud.py
   -> .ply; view (Open3D on real PC / numpy here).

## Pass/fail (plumbing)
- PASS: app builds (x86 UWP), deploys, launches on the emulator, captures the depth
  frame the emulator exposes, writes/sends depth+intrinsics, PC produces a .ply
  (explicitly empty if the emulator provides no depth — recorded as such).
- Known limitation: the emulator cannot provide REAL depth (constraint). A non-empty
  .ply from the emulator is plumbing, not real depth. Real depth/calibration/fusion/
  STL needs the physical HoloLens 1.
