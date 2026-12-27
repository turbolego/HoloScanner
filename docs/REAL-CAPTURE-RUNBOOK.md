# Real-capture runbook (Phase 5) — exact manual steps

Prereqs (BLOCKED on my side — see below):
- The HL1 capture app must be BUILT and DEPLOYED to the HoloLens 1. The app build is BLOCKED in
  this guest (no UWP toolchain — see docs/HL1-TOOLCHAIN-BLOCKER.md; do not blind-retry). A full
  VS 2022 + UWP workload (or a working UWP build method) is needed to build/deploy it.
- A PHYSICAL HoloLens 1 (the emulator cannot provide real depth — constraint).
- The PC receiver: `pc/receiver_save.py` (Ubuntu/Linux; numpy default). The PC pipeline:
  `pc/pipeline.py` (numpy TSDF -> watertight STL mm + validation report). Open3D optional.

Until the app is built + the device is available, the PC pipeline is verified only on SYNTHETIC
data (test_workflow.py PASS: watertight ~98.5mm ~100mm). Real numbers require the physical device.

## Manual steps (do these on/with the physical HoloLens 1 + the PC)

1. Connect to Device Portal: open the HoloLens 1 Device Portal (browser) at http://<HL1-IP>,
   log in (local admin). [MANUAL: provide/confirm the HL1 IP + physical access.]
2. Install the capture application: via Device Portal "Apps" (upload the .appx/MSIX) or Visual Studio
   deploy. The app must be the adapted HL1 x86 build (ShortThrowToFDepth + stream to the PC). [BLOCKED:
   needs the UWP toolchain to build; deploy needs the built app.]
3. Configure the Ubuntu receiver address: on the HL1 app, set the PC receiver URL/port (default
   pc/receiver_save.py port 5555, e.g. http://<PC-IP>:5555 or the app's configured endpoint). [MANUAL:]
   confirm the PC IP + that the receiver is reachable from the HL1 (same network / firewall).
4. Start the PC receiver: on the Ubuntu PC, `python pc/receiver_save.py --port 5555 --dataset <dir>`
   (numpy default). It listens and saves raw captures per frame. [MANUAL: start the receiver; note PC-IP/port.]
5. Launch the capture application: on the HoloLens 1, launch the capture app. [MANUAL: launch on device.]
6. Capture a real depth frame: in the app, capture one ShortThrowToFDepth frame (streams it to the
   receiver). The receiver saves it as <dataset>/frame_XXXX/{depth.npy,intrinsics.json(unit mm),pose.npy,points.ply}. [MANUAL: trigger capture on device.]
7. Retrieve calibration information: the app streams intrinsics (fx,fy,cx,cy) per frame; the receiver
   saves them. For a static rig, calibrate once (see M2) and store. [MANUAL/device: confirm intrinsics arrive.]
8. Generate and inspect the first point cloud: `python pc/pipeline.py --dataset <dir> --out first.stl`
   (or inspect <dir>/frame_0001/points.ply). This is M1 real: one depth frame -> point cloud. [PC: run pipeline; inspect .ply/STL.]
9. If anything fails: retrieve diagnostic logs — HL1: Device Portal / app debug output; PC: receiver_save
   stdout + pipeline stderr; check the stream header (width/height/intrinsics/unit), the port/firewall,
   and the dataset dir. [MANUAL: collect logs if a step fails.]

## Real M1-M4 (after a real frame is captured)
Use `pc/pipeline.py` on the real dataset (numpy default; Open3D optional). Measure: depth accuracy,
point-cloud density, registration error, reconstruction error, mesh dimensions, watertightness, STL
scale (mm). Save raw captures (receiver_save does) so reconstruction can be repeated without rescanning.
Clearly separate MEASURED (real device) results from SYNTHETIC (test_workflow) results.

## What I need from you (specific action)
To proceed to real capture I need: (a) the UWP toolchain (full VS 2022 + UWP workload, or a working
build method) so the capture app can be BUILT/DEPLOYED — currently blocked in this guest; and
(b) physical access to the HoloLens 1 (Device Portal IP + confirmation the device is available).
With those, I'll run the real M1 (one depth frame + calibration -> point cloud) and proceed M2-M4.
