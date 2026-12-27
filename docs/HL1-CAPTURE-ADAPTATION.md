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
