# HoloScanner → HoloLens 1 — Research: Risks R1–R4 (questions & answers)

Written after inspecting the cloned repos and web sources. This resolves the four
risks flagged in `docs/MILESTONE-0-feasibility.md` before any code is written.
References: `microsoft/HoloLensForCV` @ f00cc11e54f1,
`doughtmw/HoloLensForCV-Unity` @ c55ed7ccf844,
`doughtmw/ArUcoDetectionHoloLens-Unity` @ c00be39c6329,
`HoloScanner` fork @ caeca4f0ade7.

---

## R1 — Is there a short-throw depth sensor on HoloLens 1? (short vs long throw)

**Question:** The design says "use short-throw depth for close range; compare with
long throw." Does HL1 actually expose a short-throw depth sensor, or only long-throw?

**Answer: Yes — HL1 Research Mode exposes BOTH short-throw and long-throw ToF depth,
plus IR-reflectivity streams.** My earlier "long-throw only" assumption was wrong.

Evidence:
- `microsoft/HoloLensForCV` `Shared/HoloLensForCV/SensorType.h` (MIT) defines:
  `ShortThrowToFDepth`, `ShortThrowToFReflectivity`, `LongThrowToFDepth`,
  `LongThrowToFReflectivity`, and `VisibleLightLeft*/Right*` cameras. So both
  short-throw and long-throw depth + IR reflectivity are selectable sensor types.
- Hübner et al. 2020, "Evaluation of HoloLens Tracking and Depth Sensing…"
  (PMC7070293): the ToF depth camera is queried in two modes, "long throw" and
  "short throw"; short-throw ≈ 0–0.8 m, long-throw ≈ 1–4 m.
- stytim/HoloLens_ResearchMode: short-range ≈ 0.15–0.95 m, long-range ≈ 0.95–3.52 m.
- Microsoft Research blog: the depth camera (active IR, ToF) operates in a
  high-frequency near-depth mode and a far-depth mode.

Implication: the short-throw/long-throw comparison **is feasible on HL1**. Short-throw
for close range (object on turntable near the headset), long-throw for far/context.
**Caveat to verify on device:** the exact ranges, the ~0.9–1 m overlap/gap between the
two modes, and their frame rates (short ≈ 30 FPS near, long ≈ 1–5 FPS far) — confirm
with a device capture; do not assume these numbers.

---

## R2 — Can ArUco/ChArUco markers be detected in the depth camera's IR image?

**Question:** "Test whether the markers can be detected in the depth camera's IR image.
If not, use the RGB camera and calibrate it against the depth sensor."

**Answer:** HL1 Research Mode provides both IR-reflectivity streams AND visible-light
(grayscale) cameras, so markers *can* be sought in the IR image. The reference HL1
ArUco sample uses the **visible-light** cameras, not IR — so visible-light detection
is proven; IR-for-ArUco is the test the task requires.

Evidence:
- `SensorType.h` (above) exposes `ShortThrowToFReflectivity` / `LongThrowToFReflectivity`
  (IR) and `VisibleLightLeftFront/LeftLeft/RightFront/RightRight` (grayscale).
- `microsoft/HoloLensForCV` branch `feature/ArUcoMarkers`,
  `Samples/ArUcoMarkerTracker/AppMain.cpp`, enables only
  `VisibleLightLeftFront` + `VisibleLightRightFront` and runs `cv::aruco::detectMarkers`
  on those frames. So the shipped HL1 ArUco demo uses **visible light**, not IR.

Implication / test plan: implement a probe that runs ArUco detection on (a) the IR
reflectivity stream and (b) the visible-light stream, for the same ChArUco board.
- If IR works: prefer IR (it is co-registered with the ToF depth — no separate RGB–depth
  calibration needed for the board pose).
- If IR does not work: use visible-light (proven by the reference sample) and calibrate
  the visible-light camera(s) against the depth sensor (intrinsics via
  `CameraIntrinsics` + spatial perception / `SpatialPerception.cpp`).
Either way, the board pose must be fused with the ToF depth for the turntable/pose.

---

## R3 — Can the HL1 emulator validate real depth/calibration?

**Question:** Can the emulator validate real depth/calibration, or must everything be
validated on device?

**Answer: The emulator cannot validate real depth or calibration.** It provides
simulated/limited sensor streams; it is suitable for plumbing/API/build smoke tests
only, not for depth accuracy or calibration claims.

Rule (from the task, and consistent with this): never report hardware behavior as
tested unless it was run on a physical HoloLens 1. Emulator runs must be labeled as
"plumbing/API only, no real sensor data." All depth-error, fusion, scale and STL
correctness results require on-device capture.

Implication: milestones 1–4 that involve real depth/accuracy/fusion must be validated
on a physical HoloLens 1 (or explicitly marked emulator-only for plumbing). This
constrains what can be claimed without device access.

---

## R4 — Does the HL1 x86 IL2CPP + UWP Unity build actually work? (versions)

**Question:** Can the HL1 x86 UWP IL2CPP build be produced with the intended Unity /
VS / SDK / MRTK versions (the HL2 ARM64 path will not work)?

**Answer: Yes — HL1 x86 IL2CPP UWP builds are demonstrated by the reference repos.**
The fork's Unity 2019.4.22f1 is within the proven 2019.4 LTS line, so it should build;
confirm with an actual build and pick a compatible MRTK version.

Evidence:
- `doughtmw/HoloLensForCV-Unity` @ c55ed7ccf844: HL1 via Unity **IL2CPP Windows Runtime
  support**; tested with **Unity 2018.4 LTS**, VS2017/2019, min **RS4** (OS Build
  17763.678), research mode enabled; x86 plugins + `HoloLensForCV.winmd`;
  IL2CPP + allow unsafe code; add restricted capabilities
  (`perceptionSensorsExperimental`, `spatialPerception`, `webcam`, `internetClient*`).
- `doughtmw/ArUcoDetectionHoloLens-Unity` @ c00be39c6329: same stack, **Unity 2018.4 LTS
  and 2019.4 LTS**, VS2017/2019, RS4+, x86 (HL1) / ARM (HL2), IL2CPP + unsafe code,
  OpenCV ArUco.
- HoloScanner fork: Unity **2019.4.22f1** (within 2019.4 LTS), VS2019, MRTK (UPM
  `MixedReality`). The HL2 ARM64 path (ARM64 plugin, ARM64 player) does not apply to HL1.

Implication / to confirm:
1. Build the HL1 x86 IL2CPP UWP target with Unity 2019.4.22f1 (or fall back to 2018.4
   LTS if 2019.4.22f1 misbehaves) + VS2017/2019 + Win10 SDK, RS4+ device/emulator.
2. Choose an MRTK version compatible with Unity 2019.4 + x86 UWP (the fork's UPM
   `MixedReality` must be pinned appropriately).
3. If any native D3D/SharpDX is added, pin **SharpDX 3.0.2** (4.x breaks AOT/x86).
4. CI: windows-2022 runners with the legacy HL1 SDK/toolchain (per prior notes).
These are build-time confirmations — do not treat as passing until a build succeeds.

---

## Summary

| Risk | Resolved? | Bottom line |
|---|---|---|
| R1 short-throw on HL1 | **Yes (architecturally)** | HL1 has short- and long-throw ToF depth + IR reflectivity (SensorType.h). Ranges/FPS to confirm on device. |
| R2 ArUco in depth IR | **Partly** | IR reflectivity streams exist; reference ArUco uses visible-light. Probe IR vs visible-light; use IR if it works (co-registered with depth), else visible-light + calibrate to depth. |
| R3 emulator validity | **Constraint** | Emulator = plumbing/API only, no real depth/calibration; on-device required for any hardware claim. |
| R4 HL1 x86 build | **Yes (proven)** | HL1 x86 IL2CPP UWP builds demonstrated (Unity 2018.4/2019.4 LTS, VS2017/2019, RS4+). Confirm 2019.4.22f1 + MRTK with a real build. |

Remaining actions before/with milestone 1: (a) a build test for the HL1 x86 IL2CPP
target (R4), and (b) an on-device (or clearly emulator-labeled) probe of ArUco in IR vs visible-light (R2) and short/long-throw ranges/behavior (R1).
