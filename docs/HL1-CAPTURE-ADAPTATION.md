# HL1 capture app — adaptation spec (NOT built/unverified; toolchain blocked)

Grounded in verified HoloLensForCV `Tools/StreamerPV` (MIT) + SensorType.h:
- Sensor types: ShortThrowToFDepth (close range), LongThrowToFDepth (compare), IR reflectivity,
  visible-light cameras (for calibration/ArUco via RGB). HoloLens 1 exposes these (R1 verified).
- Capture pattern (from StreamerPV): MediaFrameSourceGroup -> GetLatestSensorFrame() ->
  SensorFrame.SoftwareBitmap + intrinsics (fx,fy,cx,cy). This is the pattern to capture a
  ShortThrowToFDepth frame + calibration.

Adaptation plan (to implement when the UWP toolchain is available):
1. Enable ShortThrowToFDepth (and camera for calibration/intrinsics) on the HL1.
2. On each new depth frame: convert SoftwareBitmap to uint16 mm depth; read intrinsics
   (fx,fy,cx,cy) from the frame/calib; write a frame (uint16 LE mm depth + intrinsics JSON)
   to local storage OR stream it to the PC (pc/stream_receiver.py protocol: JSON header +
   uint16 LE mm depth).
3. PC: pc/stream_receiver.py -> pc/depth_to_pointcloud.py -> .ply (view on real PC / numpy here).

Status: SPEC ONLY — not built/verified (UWP toolchain blocked; see HL1-TOOLCHAIN-BLOCKER.md).
Must NOT reuse HL2 ARM64 binaries / HL2 Research Mode APIs / AHAT / hand joints / eye-gaze.
Marker-in-IR question (M1/M3) to be tested on the physical device; if not detectable, use RGB
and calibrate it against the depth sensor.


---

## Concrete adapted capture source (KEY LOGIC — NOT built/verified; UWP toolchain blocked)

Ground truth APIs (verified in HoloLensForCV/StreamerPV): MediaFrameSourceGroup ->
GetLatestSensorFrame() -> SensorFrame.SoftwareBitmap + intrinsics; SensorType.h exposes
ShortThrowToFDepth / LongThrowToFDepth / IR / PhotoVideoCamera on HL1. This is the capture
logic to implement (when the UWP toolchain is available) — a guide, not compiled code here.

Capture per frame (HL1 x86, UWP, C++):
1. Acquire a ShortThrowToFDepth (close range) MediaFrameSourceGroup (and PhotoVideoCamera for
   RGB calibration/intrinsics if needed). Do NOT use HL2 APIs / AHAT / hand joints / eye gaze.
2. On each new frame: read SensorFrame.SoftwareBitmap -> convert to uint16 LE millimetre depth
   (HoloLens ToF is mm). Read intrinsics (fx,fy,cx,cy) from the frame/calibration.
3. Build the M1 stream frame: 4-byte BE length + JSON header {width,height,fx,fy,cx,cy,
   depth_unit:"mm", pose?(4x4 cam->world m)} + width*height uint16 LE depth mm. Send to the PC
   receiver (pc/receiver_save.py, default port 5555). Optionally also save locally.
4. PC (receiver_save.py) saves raw captures (depth.npy uint16 mm + intrinsics unit "mm" +
   pose.npy) per frame -> pc/pipeline.py reconstructs (numpy TSDF -> watertight STL mm + report).

Build/deploy (when the UWP toolchain is available in the guest or on a dev machine):
- Build the UWP x86 C++ app (VS 2022 + UWP workload + Windows 10 SDK, matching the HoloLens 1
  SDK; MRTK version pinned per docs/PORT-PLAN.md). Deploy via Device Portal / Visual Studio.
- The emulator can validate PLUMBING only (it cannot provide real depth — constraint).

Marker-in-IR question: test whether ChArUco/ArUco markers are detectable in the HL1 depth IR
image on the physical device; if not, use the RGB camera and calibrate it against the depth sensor.
