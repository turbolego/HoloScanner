"""M4 — numpy-only TSDF fusion -> marching cubes -> watertight STL (mm scale).

No Open3D (avoids the SIGILL on this non-AVX Linux host). Uses scikit-image
marching_cubes + trimesh (STL export / watertight check). Verifies the M4 pipeline
end-to-end on a synthetic sphere seen from 24 turntable poses:
  - build a TSDF volume by ray-casting each view's depth into a voxel grid (free before
    the surface, solid after, truncated),
  - skimage.measure.marching_cubes at iso=0 -> mesh,
  - trimesh: check watertight, scale m->mm, export STL, check bbox ~ object diameter.

No device: verifies the PC-side TSDF+STL pipeline on synthetic geometry.
Real M4 (real fusion/STL from the headset) needs the physical HoloLens 1.
Run: cd pc && env -u PYTHONPATH ../.venv-pc3/bin/python test_fusion_stl_numpy.py
"""
import os
import tempfile

import numpy as np
from skimage import measure
import trimesh


def _sphere_depth(h, w, intrinsics, pose_world, radius, n_pts=4000, seed=0):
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


def _make_views(n=24, h=160, w=120, radius=0.05):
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


def _build_tsdf(views, shape=(128, 128, 128), voxel=0.0025, bounds=0.16, sdf_trunc=0.01):
    """Ray-cast TSDF into a grid over [-bounds,bounds]^3. Returns sdf (float32, shape)."""
    xs = (np.arange(shape[0]) + 0.5) * voxel - bounds
    ys = (np.arange(shape[1]) + 0.5) * voxel - bounds
    zs = (np.arange(shape[2]) + 0.5) * voxel - bounds
    sdf = np.full(shape, sdf_trunc, dtype=np.float32)  # unknown = +trunc
    for depth, intr, T in views:
        fx, fy, cx, cy = intr
        C = T[:3, 3]
        R = T[:3, :3]
        h, w = depth.shape
        jj, ii = np.meshgrid(np.arange(w), np.arange(h), indexing="xy")
        x = (jj - cx) / fx
        y = (ii - cy) / fy
        d_cam = np.stack([x, y, np.ones_like(x)], axis=-1)
        d_world = np.einsum("ij,hwj->hwi", R, d_cam)
        d_world /= np.linalg.norm(d_world, axis=-1, keepdims=True)
        valid = (depth > 0) & np.isfinite(depth)
        # march each valid ray through the grid, updating sdf along it
        valid_idx = np.argwhere(valid)
        for (py, px) in valid_idx[::3]:  # subsample rays for speed
            t = depth[py, px]
            if t <= 0:
                continue
            o = C
            d = d_world[py, px]
            # march from camera to t (and a bit beyond), voxel step = voxel/2
            step = voxel / 2.0
            n = int(t / step) + 2
            ts = np.arange(1, n + 1) * step
            pts = o[None, :] + ts[:, None] * d[None, :]  # (n,3) along ray
            # grid indices (only within bounds)
            gi = np.floor((pts + bounds) / voxel).astype(np.int64)
            inside = ((gi >= 0) & (gi < shape)).all(axis=1)
            gi = gi[inside]
            if gi.size == 0:
                continue
            # distance to surface along ray: before t -> free (negative), after -> solid
            # approximate sdf: -(t - ts) for ts<t (in front), +(ts-t) for ts>t
            sdf_vals = np.where(ts[inside] < t, -(t - ts[inside]), (ts[inside] - t))
            # clamp to trunc and write min |sdf| (closest surface wins)
            sdf_vals = np.clip(sdf_vals, -sdf_trunc, sdf_trunc)
            idx = (gi[:, 0], gi[:, 1], gi[:, 2])
            # take the minimum absolute distance (nearest surface) per voxel
            cur = sdf[idx]
            new = np.where(np.abs(sdf_vals) < np.abs(cur), sdf_vals, cur)
            sdf[idx] = new
    return sdf


def test_tsdf_stl():
    outdir = tempfile.mkdtemp()
    views = _make_views(n=24, radius=0.05)
    sdf = _build_tsdf(views, shape=(128, 128, 128), voxel=0.0025, bounds=0.16, sdf_trunc=0.01)
    # marching cubes at iso=0 (inside = negative sdf)
    verts, faces, _normals, _vals = measure.marching_cubes(sdf, level=0.0)
    # verts are in voxel units; convert to meters
    voxel = 0.0025
    bounds = 0.16
    verts_m = verts * voxel - bounds
    mesh = trimesh.Trimesh(vertices=verts_m, faces=faces, process=False)
    watertight = bool(mesh.is_watertight)
    # scale m -> mm
    mesh.apply_scale(1000.0)
    stl = os.path.join(outdir, "sphere_tsdf.stl")
    mesh.export(stl)
    dims = mesh.extents
    print(f"mesh verts={len(mesh.vertices)} faces={len(mesh.faces)} watertight={watertight}")
    print(f"STL extents (mm): {dims.round(1)}  (expected ~100 for 50mm-radius sphere)")
    assert watertight, "mesh not watertight"
    dia = float(np.max(dims))
    assert abs(dia - 100.0) < 8.0, f"STL diameter {dia:.1f}mm != ~100mm (scale wrong?)"
    assert os.path.getsize(stl) > 0, "STL empty"
    print(f"PASS tsdf_stl: watertight={watertight}, diameter={dia:.1f}mm (~100mm), STL={os.path.basename(stl)} ({os.path.getsize(stl)} B)")


if __name__ == "__main__":
    test_tsdf_stl()
    print("ALL M4 NUMPY TSDF+STL TESTS PASSED (synthetic; real M4 needs device)")
