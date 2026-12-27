# THIRD_PARTY — HoloScanner → HoloLens 1 port

Sources consulted for the port. "Reuse" = code may be copied (license permits).
"Reference" = read for ideas only; no LICENSE file (all rights reserved), so do NOT
copy code. Add the exact commit SHA used at implementation time.

## Reusable (MIT)

| Repo | URL | Commit (seen) | License | Use |
|---|---|---|---|---|
| turbolego/HoloScanner (fork, base) | https://github.com/turbolego/HoloScanner | caeca4f0ade7 | MIT | Base app (Unity HL2 + C++ server) — will be ported, not copied verbatim to HL1 |
| liuzikai/HoloScanner (original) | https://github.com/liuzikai/HoloScanner | caeca4f0ade7 | MIT | Reference original |
| microsoft/HoloLensForCV | https://github.com/microsoft/HoloLensForCV | f00cc11e54f1 | MIT (Microsoft) | HL1 Research Mode sensor/stream/record component; branch `feature/ArUcoMarkers` also present |
| doughtmw/ArUcoDetectionHoloLens-Unity | https://github.com/doughtmw/ArUcoDetectionHoloLens-Unity | c00be39c6329 | MIT (Mitchell Doughty 2021) | ArUco tracking on HL1 x86 / HL2 ARM via Unity IL2CPP |

## Reference only — NO LICENSE (all rights reserved; do not copy code)

| Repo | URL | Commit (seen) | License | Use |
|---|---|---|---|---|
| Vellyxenya/mr_postprocess | https://github.com/Vellyxenya/mr_postprocess | 3eb4d7264c4a | none found | Post-processing (TSDF/hole repair/STL) — reimplement in Python/Open3D |
| doughtmw/HoloLensForCV-Unity | https://github.com/doughtmw/HoloLensForCV-Unity | c55ed7ccf844 | none found | Pattern for HL1 via Unity x86 IL2CPP — reimplement wiring |
| zderaann/HoloLensDataAcquisition | https://github.com/zderaann/HoloLensDataAcquisition | 6d2a47056289 | none found | Recorder app + extraction script — reference only |
| arnav-mathur1/HoloLens-Sensing | https://github.com/arnav-mathur1/HoloLens-Sensing | 9e56eaa17f31 | none found | HL1 long-throw depth → TCP → point cloud (NumPy/Open3D) — reference only |

## Notes

- HoloLensForCV branches checked: `master`, `feature/ArUcoMarkers`,
  `feature/SensorStreamingGroupDisplayNameFix`, `docs` (+ unrelated
  `users/GitHubPolicyService/*`).
- HoloScanner fork and original both at `caeca4f0ade7` (fork is a copy of the
  original at this commit).
- When implementing, re-pin each repo to a specific commit and re-confirm the
  license file; re-run this table if a license appears or changes.
