# HoloScanner HoloLens 1 — Build & Deploy (reproducible)

Status: BUILD BLOCKED on the C++ UWP workload in the Windows 10 Pro VM.
Deployment mechanism is READY and PROVEN (HoloLensGo was built in /tmp/hololens-build8
and deployed + ran in the HoloLens 1 emulator via WinAppDeployCmd + Device Portal).

## 1. What exists / is verified
- Emulator: Hyper-V VM "HoloLens 1 Emulator", Running, IP 172.25.25.154 (Device Portal reachable).
  HoloLensGo is installed there (prebuilt .appxupload from /tmp/hololens-build8).
- HoloLensGo: C# UWP AppContainerExe (HololensGo.csproj). Built via msbuild (deploy.ps1) producing
  HololensGo_1.0.0.0_x86.appxupload; deployed with WinAppDeployCmd + Device Package Manager API,
  launched via Device Portal task manager API. Verified running (PID 3912/2876).
- HoloScanner headset app: hololens1/Capture/StreamerPV (C++ UWP: AppMain.cpp, AppView.cpp,
  ShortThrowToFDepthCapture.cpp, StreamerPV.vcxproj, Package.appxmanifest). NOT built — no .appx exists.

## 2. Exact build command (blocked — needs C++ UWP workload)
The HoloScanner app is C++ UWP. Building it requires the C++ UWP workload MSBuild targets,
which are ABSENT in this VM:
  - v170\UAP targets (Microsoft\UAP, Store\appx, AppContainer build targets) — not present.
  - Microsoft.Windows.UI.Xaml.CSharp.targets — not present (confirmed: building
    HololensGo.csproj here fails on it).
  - VsGraphics ImageContentTask.props exists, but the AppContainer build targets do not.
The vsazure.azureedge.net feed (which serves the UWP workload/targets) is RETIRED and does not
resolve (1.1.1.1 / 8.8.8.8 / 9.9.9.9). download.microsoft.com and marketplace.visualstudio.com
are reachable. So the UWP workload/targets cannot be downloaded into this VM.

Attempted build (blocked, do not expect success):
  msbuild StreamerPV.vcxproj /t:Build /p:Configuration=Release /p:Platform=x86
  -> fails: missing UWP AppContainer targets / BaseOutputPath (MSB4019 / config error).

## 3. Smallest specific action to unblock the build (then HoloScanner deploys)
Provide ONE of:
  (a) An offline payload containing the C++ UWP workload targets (v170 UAP/AppContainer targets
      and Microsoft.Windows.UI.Xaml.CSharp.targets), OR
  (b) A network/DNS fix so a reachable VS feed (vsazure or a mirror) is available to install the
      UWP workload.
Then run: msbuild StreamerPV.vcxproj /t:Build /p:Configuration=Release /p:Platform=x86
producing StreamerPV.appx / .appxupload, and deploy:
  WinAppDeployCmd.exe install -file <StreamerPV.appx> -dependency <deps> <emulator-ip>
  (or the repo deploy.ps1 with -ProjectPath hololens1/Capture/StreamerPV/StreamerPV.vcxproj
   and -DeviceIp 172.25.25.154).
Dependencies (as used by HoloLensGo): Microsoft.NET.Native.Framework.1.3, Microsoft.NET.Native.Runtime.1.4,
Microsoft.VCLibs.x86.14.00 (adjust to StreamerPV's actual manifest deps).

## 4. Honest test status
- Emulator: HoloLensGo built + deployed + ran. HoloScanner itself: NOT built, NOT deployed, NOT run
  (no .appx; build blocked on C++ UWP workload).
- Synthetic: NumPy reconstruction pipeline validated earlier (M1-M4 PASS, e2e PASS,
  102.5mm for 100mm, watertight STL PASS) — this is the Python receiver, not the HoloLens app.
- Physical HoloLens 1: none (no deployment, no real depth capture; Device Portal IP not requested).
- Not yet tested: the HoloScanner StreamerPV capture app (not built/run; no real depth).

