# HL1 x86 toolchain blocker (UWP workload will not install)

Status: **BLOCKED — cannot build the HL1 x86 UWP capture app in the guest.**

Symptom: VS 2022 BuildTools in the guest has VCTools (`cl.exe` 14.44.35207) but the
**UniversalTools (UWP) workload / UWP C++ targets / UWP SDK headers are absent**. Without
them the HoloLensForCV UWP C++ samples (and the adapted capture app) cannot be built.

Attempts (all failed to install UWP):
1. `vs_installer modify --add Microsoft.VisualStudio.Workload.UniversalTools` — hung/stuck;
   `vs_installer`/`setup` kept the SAME PIDs (4852/8104/8480/9212) across ~30+ min checks,
   Responding=True but no progress, UWP still absent.
2. `vs_installer modify --add` 4 component IDs (UniversalTools, UWP, UWP.Cpp, VC.UWP) — same
   frozen-PID hang; UWP still absent.
3. Fresh bootstrapper install (`vs_BuildTools.exe --add Microsoft.VisualStudio.Workload.UniversalTools
   --includeRecommended --quiet --wait`) — completed (vs_installer exited) but UWP still absent
   (no UniversalTools workload, no MSBuild\Microsoft\Windows.UI.Xaml.CSharp.targets, no
   ...\v10.0\Include\...\um\windows.ui.xaml.h). Note: first attempt failed to download because
   `C:\BuildTools` did not exist (fixed by mkdir, then the install ran but did not add UWP).

Evidence: repeated state checks show UniversalTools workload path empty and no UWP C++ targets/
headers, while cl.exe (VCTools) is present.

Unblock options (need user):
- Provide a full VS 2022 (not BuildTools) with the UWP workload in the guest, OR
- Provide a working UWP workload install method, OR
- Accept the app build as blocked and I proceed with the app spec/plan + PC-side synthetic work only.

Known limitation (independent of toolchain): the emulator cannot provide REAL depth (constraint);
real M1–M4 need the physical HoloLens 1. This blocker is separate — it prevents even the
plumbing build/deploy/validate in the guest.
4. Fresh bootstrapper install (C:\BuildTools\vs_BuildTools.exe --add Microsoft.VisualStudio.Workload.UniversalTools --includeRecommended --quiet --wait) — downloaded 4,472,384 B, ran, **installer exit 0**, but verify STILL shows no UniversalTools workload / no UWP C++ targets / no UWP SDK headers. So even a zero-exit fresh install does not add UWP in this guest.

Conclusion: reproducible across 4 methods (modify-workload hung, modify-4-components hung, fresh-bootstrapper exit-0-no-UWP, earlier 600s-timeout partial). The guest VS 2022 BuildTools cannot supply the UWP (UniversalTools) workload/components. Unblock needs a full VS 2022 (not BuildTools) with UWP, or a working UWP workload install method, or accepting the app build as blocked (then proceed with app spec/plan + PC-side synthetic work only).
