"""M3 — numpy-only multi-view fusion (no Open3D, so no SIGILL on non-AVX hosts).

Self-contained: generates synthetic turntable views of a sphere, back-projects each to
camera points, applies the camera-to-world pose, merges, voxel-downsamples, and checks
the result is a coherent sphere (near expected radius, no wild outliers). Verifiable on
this non-AVX Linux host (no open3d import).

The Open3D TSDF -> watertight mesh -> STL (mm scale) path is in test_fusion_stl.py; it
SIGILLs on this non-AVX Linux host (open3d) and runs on the real Windows 11 PC (CPU
first, AVX). Real M3/M4 need the physical HoloLens 1.

Run: cd pc && env -u PYTHONPATH ../.venv-pc3/bin/python test_fusion_numpy.py
"""
import numpy as np


def _sphere_depth(h, w, intrinsics, pose_world, radius, n_pts=4000, seed=0):
    """Depth map (h,w) meters of a sphere (origin, radius) from camera pose (cam-to-world)."""
    rng = np.random.default_rng(seed)
    dirs = rng.normal(size=(n_pts, 3))
    dirs /= np.linalg.norm(dirs, axis=1, keepdims=True)
    C = pose_world[:3, 3]
    R = pose_world[:3, :3]
    fx, fy, cx, cy = intrinsics
    jj, ii = np.meshgrid(np.arange(w), np.arange(h), indexing="xy")
    x = (jj - cx) / fx
    y = (ii - cy) / fy
    d_cam = np.stack([x, y, np.ones_like(x)], axis=-1)
    d_world = np.einsum("ij,hwj->hwi", R, d_cam)
    d_world /= np.linalg.norm(d_world, axis=-1, keepdims=True)
    Cd = np.einsum("hwi,i->hw", d_world, C)
    C2 = float(C @ C)
    disc = Cd**2 - (C2 - radius**2)
    valid = disc >= 0
    t = np.where(valid, -Cd + np.sqrt(np.maximum(disc, 0)), np.nan)
    depth = np.where(valid & (t > 0), t, 0.0).astype(np.float64)
    depth[~valid | ~(t > 0)] = 0.0
    return depth


def _make_views(n=24, h=160, w=120, intrinsics=None, radius=0.05):
    if intrinsics is None:
        intrinsics = (300.0, 300.0, w / 2, h / 2)
    views = []
    for k in range(n):
        az = 2 * np.pi * k / n
        dist = 0.30
        C = np.array([dist * np.sin(az), 0.0, dist * np.cos(az)])
        f = -C / np.linalg.norm(C)
        up = np.array([0, 1, 0])
        r = np.cross(up, f); r /= np.linalg.norm(r)
        u = np.cross(f, r)
        R = np.stack([r, u, f], axis=1)
        T = np.eye(4); T[:3, :3] = R; T[:3, 3] = C
        depth = _sphere_depth(h, w, intrinsics, T, radius, seed=k)
        views.append((depth, intrinsics, T))
    return views


def back_project(depth, intrinsics, depth_unit="mm"):
    fx, fy, cx, cy = intrinsics
    z = np.asarray(depth, dtype=np.float64)
    if depth_unit == "mm":
        z = z / 1000.0
    h, w = z.shape
    valid = np.isfinite(z) & (z > 0)
    jj, ii = np.meshgrid(np.arange(w), np.arange(h), indexing="xy")
    x = (jj - cx) * z / fx
    y = (ii - cy) * z / fy
    return np.stack([x[valid], y[valid], z[valid]], axis=1)


def voxel_downsample(pts, voxel=0.002):
    keys = np.floor(pts / voxel).astype(np.int64)
    _, first = np.unique(keys, axis=0, return_index=True)
    return pts[np.sort(first)]


def test_numpy_fusion():
    views = _make_views(n=24, radius=0.05)
    all_pts = []
    for depth, intr, T in views:
        cam_pts = back_project(depth, intr, depth_unit="m")
        all_pts.append((T[:3, :3] @ cam_pts.T).T + T[:3, 3])
    world = np.vstack(all_pts)
    fused = voxel_downsample(world, voxel=0.002)
    r = np.linalg.norm(fused, axis=1)
    frac_in_shell = float(np.mean((r > 0.05 - 0.01) & (r < 0.05 + 0.01)))
    max_r = float(r.max())
    print(f"views=24 raw pts={len(world)} fused pts={len(fused)} "
          f"radius mean={r.mean():.4f} max={max_r:.4f} frac_in_shell={frac_in_shell:.3f}")
    assert len(fused) > 1000, f"too few fused pts ({len(fused)})"
    assert frac_in_shell > 0.9, f"fusion not coherent: frac_in_shell={frac_in_shell:.3f}"
    assert max_r < 0.25, f"wild outlier max_r={max_r:.3f}"
    print(f"PASS numpy_fusion: {len(fused)} fused pts coherent sphere (r~{r.mean():.3f}m, shell frac {frac_in_shell:.2f})")


if __name__ == "__main__":
    test_numpy_fusion()
    print("ALL M3 NUMPY-ONLY FUSION TESTS PASSED (synthetic; real M3 needs device)")
