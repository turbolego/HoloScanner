# HoloScanner → HoloLens 1 port — Milestone 0: Feasibility report

Status: **DRAFT for review. No code written.** Per the milestone plan, this is
the feasibility report only; stop here and report before any implementation.

Target: port/rewrite [turbolego/HoloScanner](https://github.com/turbolego/HoloScanner)
(ETHZ HS2022 in-hand scanner, originally HoloLens 2) to **HoloLens 1** (x86), working
in the existing fork — **no new fork**.

---

## 1. What HoloScanner is (as found)

A two-part system:

- **Headset app** — Unity 2019.4.22f1 (Windows, UWP) app (`UnitySample/`) running on
  HoloLens 2 (ARM64). Sensor access is via a C++/WinRT component `HL2UnityPlugin/`
  (ARM64 `.dll` + `.winmd`) that wraps the **HoloLens 2 Research Mode API**
  (AHAT short-throw + long-throw depth, IMU, hand tracking, head/eye gaze, AHAT
  extrinsics, depth LUT). It streams depth/point-cloud + calibration to the PC over
  TCP and streams a reconstructed point cloud back for visualization. Uses MRTK.
  Built ARM64, deployed via Device Portal.
- **Server app** — C++ (`CPP/`, CMake, Boost optional, Open3D, libigl, DirectXMath,
  Eigen): `DepthProcessor`/`Registrator`/`TCPDataSource` — depth→point cloud,
  registration, streaming back to the headset. Tested on macOS Apple Silicon; Windows
  needs source modifications (per README).
- **Post-processing** — separate repo `Vellyxenya/mr_postprocess` (C++/libigl/Open3D:
  TSDF fusion, denoising, hole repair, STL export). Not vendored here.

Reference repos read (see `THIRD_PARTY.md`): `liuzikai/HoloScanner` (original),
`microsoft/HoloLensForCV` (HL1 Research Mode, MIT), `doughtmw/HoloLensForCV-Unity`
(HL1 via Unity x86 IL2CPP), `doughtmw/ArUcoDetectionHoloLens-Unity` (ArUco on
HL1 x86/HL2 ARM, MIT), `zderaann/HoloLensDataAcquisition` (Recorder),
`arnav-mathur1/HoloLens-Sensing` (HL1 long-throw depth → TCP → point cloud).

---

## 2. HL1 constraints (from the task)

- HoloLens 1 is **x86**. Do **not** reuse HL2 ARM64 binaries, HL2 Research Mode
  APIs, AHAT, hand joints, or eye tracking.
- Verify compatible VS / Unity / Windows SDK / MRTK versions before writing code.
- PC side: Windows 11, **Python + Open3D, CPU first**.
- Reuse code only if its license allows. Keep `THIRD_PARTY.md` (URL, commit, license).
- The emulator **cannot** validate real depth. Never report hardware behavior as
  tested unless run on the device.
- Design: headset on fixed stand, object on turntable with a ChArUco board for pose
  (in-hand later). Use short-throw depth for close range, compare with long throw.
  Headset captures/streams; PC does calibration correction, segmentation, frame
  averaging, TSDF fusion, hole repair, STL export. Test whether markers are
  detectable in the depth camera's IR image; if not, use RGB and calibrate against
  depth. Replace eye-gaze controls with PC controls first.

---

## 3. Ports (HL2 → HL1) and what is rewritten

| Piece | HL2 today | HL1 target | Action |
|---|---|---|---|
| Headset sensor plugin | `HL2UnityPlugin/` C++/WinRT **ARM64** wrapping HL2 Research Mode (AHAT + long-throw depth, IMU, hands, eyes) | HL1 Research Mode via `microsoft/HoloLensForCV` (MIT), **x86** UWP (native C++) and/or Unity IL2CPP x86 (`HoloLensForCV-Unity` pattern) | **Rewrite** the plugin against HL1 Research Mode. Remove AHAT/short-throw, hands, eyes. Use HL1 long-throw depth + RGB + IMU. |
| Unity app | `UnitySample/` Unity 2019.4.22f1 UWP **ARM64** + MRTK | UWP **x86**, IL2CPP, allow unsafe code, restricted capabilities (`perceptionSensorsExperimental`, `spatialPerception`, `webcam`, `internetClient*`) | **Rewrite** build target x86, swap sensor plugin, replace eye-gaze with **PC controls**, remove hand/eye meshes. Verify Unity/MRTK version. |
| Server (CPP/) | C++ Open3D/libigl, depth→PCL→registration→stream | Per task, PC side = **Python + Open3D, CPU first** | **Reimplement** the processing pipeline in Python/Open3D (the C++ `CPP/` is reference; the task specifies Python/Open3D). Keep the TCP wire contract. |
| Post-process (mr_postprocess) | C++/libigl TSDF/hole-repair/STL | Python/Open3D (TSDF fusion, hole repair, STL) | **Reimplement** in Python/Open3D (no license — see §6). |
| Markers/pose | (not in base; ArUco added via refs) | ChArUco board on turntable; test depth-IR detection, else RGB + calibrate to depth | **New**: ArUco/ChArUco tracking on HL1 (`HoloLensForCV` `feature/ArUcoMarkers` branch and/or `ArUcoDetectionHoloLens-Unity` MIT). |
| Controls | eye-gaze button | **PC controls** (first), then simple headset UI | **Rewrite** input; eye-gaze removed. |

Short-throw vs long-throw: see risk R1 — HL1 has a **single long-throw ToF depth
sensor**; the AHAT short-throw sensor is HL2-only, so the "short-throw vs long-throw"
comparison may not be possible on HL1 hardware (needs verification).

---

## 4. Versions / toolchain (to verify before code)

- **Unity**: fork uses **2019.4.22f1**. `HoloLensForCV-Unity` and
  `ArUcoDetectionHoloLens-Unity` were tested with **Unity 2018.4 LTS and 2019.4 LTS**
  (x86 IL2CPP + unsafe code). Plan: Unity **2019.4 LTS** (prefer 2019.4.22f1 only if
  it is confirmed to build HL1 x86 IL2CPP; else 2018.4 LTS). *Verify.*
- **Visual Studio**: fork VS2019 (VS2022 up to 2022.10.17 for HL2). HL1 refs use
  **VS2017/2019** + Windows 10 SDK (legacy UWP/HL1 toolchain). CI (per prior notes)
  runs on **windows-2022** runners but with the legacy HL1 SDK/toolchain. *Verify the
  exact SDK/VS pairing for x86 UWP + IL2CPP.*
- **Windows SDK**: Windows 10 SDK (legacy UWP / HoloLens 1). Tested firmware
  **RS4+, OS Build 17763.678**. *Verify current HL1 requirements.*
- **MRTK**: fork uses UPM `MixedReality` (MRTK). Must pick a version compatible with
  Unity 2019.4 LTS + HL1 x86 UWP. *Verify.*
- **Open3D**: PC side Python + Open3D, **CPU first** (matches `arnav-mathur1`
  NumPy/Open3D approach). The C++ `CPP/` uses Open3D C++ (reference only).
- **SharpDX 3.0.2** (prior note): if any native D3D/SharpDX is used on HL1 x86,
  pin **3.0.2** (4.x breaks AOT/x86). Unity's UWP graphics normally handles this;
  only relevant if adding native D3D. *Verify if used.*
- **Boost**: only needed by the C++ `CPP/` server (optional). If reimplementing in
  Python/Open3D, not required.

---

## 5. Licenses (summary — full list in `THIRD_PARTY.md`)

Reusable (MIT):
- `turbolego/HoloScanner` / `liuzikai/HoloScanner` — MIT (the base app).
- `microsoft/HoloLensForCV` — MIT (Microsoft) — HL1 Research Mode.
- `doughtmw/ArUcoDetectionHoloLens-Unity` — MIT — ArUco on HL1 x86/HL2 ARM.

**No LICENSE file (all rights reserved — reference only, do not copy code):**
- `Vellyxenya/mr_postprocess` (post-processing)
- `doughtmw/HoloLensForCV-Unity` (Unity x86 IL2CPP pattern)
- `zderaann/HoloLensDataAcquisition` (Recorder)
- `arnav-mathur1/HoloLens-Sensing` (HL1 depth→TCP→point cloud)

So the port can build on MIT-licensed code (HoloScanner + HoloLensForCV +
ArUcoDetection) but must **reimplement** anything derived from the no-license repos.

---

## 6. Risks / open questions (flag, do not guess)

- **R1 — Short-throw sensor**: HL1 has only a long-throw ToF depth sensor; AHAT
  short-throw is HL2-only. The task's "short-throw for close range; compare with
  long throw" may not be possible on HL1. Confirm HL1 depth near-range (~0.5 m?) and
  whether close range must use long-throw near-field or RGB. **Needs verification.**
- **R2 — Research Mode API surface**: HL1 (HoloLensForCV) vs HL2 (HoloLens2ForCV)
  differ; the ARM64 HL2 plugin cannot be reused. The exact HL1 sensor/calibration
  APIs and whether markers are detectable in the **depth IR image** must be confirmed
  (else RGB + calibration to depth).
- **R3 — Emulator limitation**: the HL1 emulator cannot validate real depth/calibration.
  All depth/accuracy claims require on-device runs; the emulator is for plumbing only.
  Do not report hardware behavior as tested without a device.
- **R4 — Build compatibility**: confirm Unity 2019.4.22f1 (or 2018.4 LTS) + MRTK +
  x86 IL2CPP + UWP actually builds for HL1; the HL2 ARM64 plugin path does not.
- **R5 — No-license repos**: `mr_postprocess`, `HoloLensForCV-Unity`,
  `HoloLensDataAcquisition`, `HoloLens-Sensing` cannot be copied; the PC pipeline and
  the Unity x86 wiring must be reimplemented (algorithms may be described, not copied).
- **R6 — PC side language**: task specifies Python+Open3D; the existing C++ `CPP/`
  server and C++ `mr_postprocess` would be replaced by Python/Open3D. Confirm the
  TCP data contract (formats, calibration, timestamps) to preserve interop.
- **R7 — Turntable/ChArUco rig**: fixed stand + turntable + ChArUco board for pose;
  needs a physical setup plan (not code). In-hand scanning is later.

---

## 7. Recommended path (for milestone 1 onward)

Milestone 1 (next): record **one depth frame with calibration** on HL1 (via
HoloLensForCV / HoloLensForCV-Unity x86 IL2CPP), stream to the PC, and view it as a
point cloud in Python/Open3D. Build/run steps, a pass/fail test, and known problems
will be provided with that milestone. Before that, resolve R1 (short-throw availability)
and R4 (Unity/MRTK/x86 IL2CPP build) — these gate milestone 1.

---
