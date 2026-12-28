# THIRD_PARTY — HoloScanner → standalone HoloLens 1 app (M1)

Standalone: all capture/processing/export run on the headset. **No network / no PC stream during use.**
PC (if at all) only for building, installing and testing. Reuse only if the license permits; verify
in the actual repo at implementation time.

## Reused (license verified / to re-verify before copying)

| Repo | URL | License | Use in this app |
|---|---|---|---|
| microsoft/HoloLensForCV | https://github.com/microsoft/HoloLensForCV | MIT (Microsoft) | HL1 Research Mode sensor capture (`MediaFrameSourceGroup`, `SensorFrame`, `CameraIntrinsics`, `SpatialPerception`) — `Shared/HoloLensForCV` |
| DirectXToolKit (Microsoft) | https://github.com/microsoft/DirectXToolKit | MIT | `SimpleMath`/helpers (`Shared/Rendering`) |
| turbolego/HoloScanner (base) | https://github.com/turbolego/HoloScanner | MIT | Base app skeleton (hololens1/Capture), MIT preserved |

## Reference only — NO license (all rights reserved; do NOT copy code)

| Repo | URL | Why reference-only |
|---|---|---|
| zderaann/HoloLensDataAcquisition | https://github.com/zderaann/HoloLensDataAcquisition | no LICENSE found; recorder app pattern only |
| Vellyxenya/mr_postprocess | https://github.com/Vellyxenya/mr_postprocess | no LICENSE; TSDF/hole/STL reimplemented natively on-device (not copied) |
| doughtmw/HoloLensForCV-Unity | https://github.com/doughtmw/HoloLensForCV-Unity | no LICENSE; x86 IL2CPP wiring pattern only |
| doughtmw/ArUcoDetectionHoloLens-Unity | https://github.com/doughtmw/ArUcoDetectionHoloLens-Unity | MIT — but Unity-hosted; ArUco algorithm (OpenCV) reused in native C++ in M3, not the Unity host |
| arnav-mathur1/HoloLens-Sensing | https://github.com/arnav-mathur1/HoloLens-Sensing | no LICENSE; HL1 long-throw→point-cloud reference only |

## On-device processing (M1/M3)
TSDF fusion, marching cubes, noise removal, hole closing and binary STL export are implemented
natively on-device (no Open3D/numpy assumed on HL1). Not derived from any no-license repo.

## Notes
- M1 as delivered: local short-throw depth + IR capture, depth image + point cloud rendering,
  min/max logging, save of raw depth/intrinsics/pose (+IR) to LocalFolder, long-throw diagnostic
  toggle, OS-build/Research-Mode logging. **No network during use** (manifest networking caps removed).
- On-screen numeric HUD text and full save file I/O (IR PNG encode) are deferred/partial — see log.
  All runtime behavior is UNTESTED on a physical HoloLens 1 (emulator has no real depth).
