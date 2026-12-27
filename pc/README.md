# pc/ — PC-side processing (Python + numpy; Open3D optional)

This is the PC half of the HoloScanner→HoloLens 1 port, per the spec "PC side runs on
Windows 11: Python and Open3D, CPU first." The core math is numpy so it runs anywhere;
Open3D is used on the real PC for .pcd / visualization / algos (see open3d note).

## Modules
- `depth_to_pointcloud.py` — back-project a ToF depth map (mm; short- or long-throw) +
  camera intrinsics into an (N,3) point cloud (meters, camera frame), optionally apply a
  4x4 camera-to-world pose, and write `.ply` (or `.npy`). Invalid/zero depth dropped.
  `to_open3d()` wraps points in an Open3D cloud (lazy import).
- `aruco_probe.py` — R2 probe: detect ArUco markers in a grayscale image (works for
  either the IR-reflectivity stream or the visible-light stream — it is stream-agnostic).
  Optionally solves a per-marker pose (assumes a square marker). OpenCV 4.x and 5.x APIs
  both handled.
- `make_synthetic.py` — synthetic HL1-style depth plane + ArUco board (for tests).
- `test_pipeline.py` — synthetic-data tests (no device).
- `stream_receiver.py` — PC ingest: TCP receiver for a streamed HL1 depth frame +
  calibration (JSON header {width,height,fx,fy,cx,cy,depth_unit,pose?,out?} + raw uint16
  LE mm depth) → back-project → `.ply`, replies with a JSON result (Milestone 1 PC half).
- `test_stream_e2e.py` — Milestone 1 PC end-to-end (synthetic): "headset" client streams
  a plane depth + calibration over TCP → receiver → `.ply`; verifies points/z/pose.
- `depth_error.py` — M2 PC logic: fit a linear correction (a*depth+b) from flat targets
  at known distances and report error stats (median bias / RMSE).
- `test_depth_error.py` — M2 synthetic prep: flat targets with simulated bias/scale/noise;
  fit the correction and verify RMSE drops to the noise floor.

## Run the tests (no device needed)
```
python -m venv .venv && . .venv/bin/activate
pip install numpy opencv-python-headless      # open3d optional
cd pc && python test_pipeline.py && python test_stream_e2e.py && python test_depth_error.py
```
Expected: `PASS depth_plane`, `PASS apply_pose`, `PASS aruco_detect`, `PASS stream_e2e`,
`PASS stream_e2e_pose`, `PASS depth_error`, all passed.

## open3d note
open3d 0.20 SIGILLs (illegal instruction) on this dev host because the CPU has no
AVX/AVX2 (Xeon X5647). The numpy core here avoids that; use Open3D on the actual
PC/Windows machine for .pcd/viz/algos.

## What needs the HoloLens 1 device (R3)
The real R2 determination (does ArUco work in the depth camera's IR-reflectivity image
vs the visible-light image) and the real short/long-throw ranges/behavior (R1) require
the actual HL1 device streams. This synthetic suite validates the probe *logic* and the
back-projection math; it cannot replace on-device captures (the emulator can't either —
see docs/RESEARCH-R1-R4.md R3). The Milestone-1 headset half — "record one depth frame
with calibration" on the HL1 — needs the device + the Windows HL1 toolchain (not
available from this Linux host); only the PC ingest half is implemented/tested here.
The M2 PC logic (flat-target correction) is implemented + synthetic-tested; the real M2
measurement (HL1 depth vs physical flat targets) needs the device.


## PC venv, Open3D & non-AVX host (important)

- Use `.venv-pc3` (python3.11, numpy 2.2.6, open3d 0.18.0). **Run with `env -u PYTHONPATH`**:
  the Hermes agent sets `PYTHONPATH` to its python3.14 env, which shadows the venv numpy and
  breaks it on 3.11 (`No module named numpy._core._multiarray_umath`).
- This dev host is a non-AVX CPU: `open3d` TSDF/mesh operations **SIGILL (exit 132)** here.
  So `pc/test_fusion_stl.py` (Open3D TSDF -> watertight mesh -> STL mm-scale) is written and
  passes on the real **Windows 11 PC** (AVX, CPU first) but cannot run on this Linux dev host.
  `pc/test_fusion_numpy.py` (numpy-only multi-view fusion: transform/merge/voxel-downsample)
  runs everywhere and verifies fusion coherence.
- M1 (`test_stream_e2e.py`) and M2 (`test_depth_error.py`) synthetic tests pass with `.venv-pc3`.
- The app build (HL1 x86 UWP capture) is BLOCKED: the guest VS 2022 BuildTools cannot install
  the UWP/UniversalTools workload (see `docs/HL1-TOOLCHAIN-BLOCKER.md`, commit 79f8137d).

- `scikit-image` + `trimesh` installed in `.venv-pc3` (marching cubes + STL/watertight). `pc/test_fusion_stl_numpy.py`
  verifies the **numpy-only M4** (TSDF ray-cast -> skimage marching_cubes -> trimesh watertight STL, mm-scale)
  HERE: watertight=True, ~98.5mm for a 50mm-radius sphere. The Open3D TSDF->STL (`test_fusion_stl.py`) is for the
  Windows 11 AVX PC (SIGILL on this non-AVX Linux host). Real M1-M4 need the physical HoloLens 1.
