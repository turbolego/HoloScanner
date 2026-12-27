"""M3 (multi-view fusion) + M4 (watertight STL, mm scale) — SYNTHETIC (no device).

Simulates a turntable: N camera poses around a synthetic sphere, renders a depth map
per pose (z-buffer), fuses with Open3D TSDF, extracts a mesh, checks watertight, scales
m->mm, exports STL, and checks the STL bbox matches the object diameter (mm scale).

No device: verifies the PC-side fusion/STL pipeline end-to-end on synthetic geometry.
Real M3/M4 (turntable poses from the headset, real fusion/STL) need the physical HoloLens 1.
Run: cd pc && env -u PYTHONPATH ../.venv-pc3/bin/python test_fusion_stl.py
"""
import os
import tempfile

import numpy as np
import open3d as o3d


def _sphere_depth(h, w, intrinsics, pose_world, radius, n_pts=4000, seed=0):
    """Depth map (h,w) meters of a sphere (origin, radius) seen from camera pose
    (camera-to-world 4x4, world = pose_world @ cam). z-buffer projection."""
    rng = np.random.default_rng(seed)
    dirs = rng.normal(size=(n_pts, 3))
    dirs /= np.linalg.norm(dirs, axis=1, keepdims=True)
    pts = dirs * radius  # surface points (world)
    C = pose_world[:3, 3]
    R = pose_world[:3, :3]
    fx, fy, cx, cy = intrinsics
    jj, ii = np.meshgrid(np.arange(w), np.arange(h), indexing="xy")
    x = (jj - cx) / fx
    y = (ii - cy) / fy
    d_cam = np.stack([x, y, np.ones_like(x)], axis=-1)  # (h,w,3) camera-frame rays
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


def _make_views(n=24, h=160, w=120, intrinsics=(300.0, 300.0, w / 2, h / 2), radius=0.05):
    views = []
    for k in range(n):
        az = 2 * np.pi * k / n
        dist = 0.30
        C = np.array([dist * np.sin(az), 0.0, dist * np.cos(az)])
        f = -C / np.linalg.norm(C)  # camera +z (forward) toward origin
        up = np.array([0, 1, 0])
        r = np.cross(up, f); r /= np.linalg.norm(r)
        u = np.cross(f, r)
        R = np.stack([r, u, f], axis=1)  # columns = camera axes in world
        T = np.eye(4); T[:3, :3] = R; T[:3, 3] = C
        depth = _sphere_depth(h, w, intrinsics, T, radius, seed=k)
        views.append((depth, intrinsics, T))
    return views


def test_fusion_and_stl():
    outdir = tempfile.mkdtemp()
    views = _make_views(n=24, radius=0.05)
    voxel_len = 0.002  # 2 mm voxels
    voxel_size = 0.05  # 5 cm volume
    sdf_trunc = 0.01
    volume = o3d.geometry.TSDFVolume(voxel_length=voxel_len, voxel_size=voxel_size, sdf_trunc=sdf_trunc)
    for depth, intr, T in views:
        fx, fy, cx, cy = intr
        K = np.array([[fx, 0, cx], [0, fy, cy], [0, 0, 1]])
        volume.integrate(depth, K, T)
    mesh = volume.extract_mesh()
    watertight = mesh.is_watertight()
    mesh.scale(1000.0, np.zeros(3))  # m -> mm for STL
    stl = os.path.join(outdir, "sphere.stl")
    o3d.io.write_triangle_mesh(stl, mesh)
    bbox = mesh.get_axis_aligned_bounding_box()
    dims = np.array(bbox.get_maximum()) - np.array(bbox.get_minimum())
    print(f"mesh {len(mesh.vertices)} verts, watertight={watertight}")
    print(f"STL bbox (mm): {dims.round(1)}  (expected ~100 for 50mm-radius sphere)")
    assert watertight, "mesh not watertight"
    dia = float(np.max(dims))
    assert abs(dia - 100.0) < 5.0, f"STL diameter {dia:.1f}mm != ~100mm (scale wrong?)"
    assert os.path.getsize(stl) > 0, "STL empty"
    print(f"PASS fusion_stl: watertight={watertight}, diameter={dia:.1f}mm (~100mm), STL={os.path.basename(stl)} ({os.path.getsize(stl)} B)")


if __name__ == "__main__":
    test_fusion_and_stl()
    print("ALL M3/M4 SYNTHETIC TESTS PASSED (synthetic; real M3/M4 need device)")
