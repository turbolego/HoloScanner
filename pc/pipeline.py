"""Phase 6 reproducible pipeline: raw captures -> calibration -> fusion -> TSDF -> watertight STL (mm) -> validation report.

Numpy default (runs on any CPU, incl. non-AVX). Open3D optional (--open3d; for AVX machines; note open3d 0.20 SIGILLs on non-AVX).

Dataset layout (one dir per capture session):
  <dir>/view_XXXX/depth_mm.npy   uint16/uint32 depth in millimetres (0/invalid = drop)
  <dir>/view_XXXX/intrinsics.json {"fx","fy","cx","cy"}
  <dir>/view_XXXX/pose.npy   4x4 camera-to-world (meters); identity if absent

Outputs: <out>.stl (millimetres, watertight if possible) + <out>_report.json (metrics).
No device needed for synthetic datasets; real datasets come from the HL1 receiver (receiver_save.py).
"""
import argparse
import json
import os
import sys

import numpy as np

from test_fusion_stl_numpy import _build_tsdf  # verified TSDF (watertight in test_fusion_stl_numpy)


def load_views(d):
    views = []
    for name in sorted(os.listdir(d)):
        vdir = os.path.join(d, name)
        if not os.path.isdir(vdir):
            continue
        dpath = os.path.join(vdir, "depth.npy")
        ipath = os.path.join(vdir, "intrinsics.json")
        ppath = os.path.join(vdir, "pose.npy")
        if not (os.path.exists(dpath) and os.path.exists(ipath)):
            continue
        depth = np.load(dpath).astype(np.float64)
        with open(ipath) as f:
            intr = json.load(f)
        unit = intr.get("unit", "mm")
        if unit == "mm":
            depth = depth / 1000.0
        K = (intr["fx"], intr["fy"], intr["cx"], intr["cy"])
        pose = np.load(ppath) if os.path.exists(ppath) else np.eye(4)
        views.append((depth, K, pose))  # meters
    return views


def back_project(depth_m, K):
    fx, fy, cx, cy = K
    z = np.asarray(depth_m, dtype=np.float64)
    h, w = z.shape
    valid = np.isfinite(z) & (z > 0)
    jj, ii = np.meshgrid(np.arange(w), np.arange(h), indexing="xy")
    x = (jj - cx) * z / fx
    y = (ii - cy) * z / fy
    return np.stack([x[valid], y[valid], z[valid]], axis=1)


def build_tsdf(views, shape=None, voxel=0.0025, bounds=0.16, sdf_trunc=0.01):
    """Ray-cast TSDF into a grid over [-bounds,bounds]^3 (numpy). views: (depth_m, K, T).
    shape defaults to 2*bounds/voxel so the grid exactly fills the bounds (consistent)."""
    if shape is None:
        shape = tuple(int(round(2 * bounds / voxel)) for _ in range(3))
    xs = (np.arange(shape[0]) + 0.5) * voxel - bounds
    ys = (np.arange(shape[1]) + 0.5) * voxel - bounds
    zs = (np.arange(shape[2]) + 0.5) * voxel - bounds
    sdf = np.full(shape, sdf_trunc, dtype=np.float32)
    for depth, K, T in views:
        fx, fy, cx, cy = K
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
        valid_idx = np.argwhere(valid)
        step = voxel / 2.0
        for (py, px) in valid_idx[::3]:  # subsample rays (matches verified test_fusion_stl_numpy)
            t = depth[py, px]
            if t <= 0:
                continue
            o, d = C, d_world[py, px]
            n = int(t / step) + 2
            ts = np.arange(1, n + 1) * step
            pts = o[None, :] + ts[:, None] * d[None, :]
            gi = np.floor((pts + bounds) / voxel).astype(np.int64)
            inside = ((gi >= 0) & (gi < shape)).all(axis=1)
            gi = gi[inside]
            if gi.size == 0:
                continue
            sdf_vals = np.where(ts[inside] < t, -(t - ts[inside]), (ts[inside] - t))
            sdf_vals = np.clip(sdf_vals, -sdf_trunc, sdf_trunc)
            idx = (gi[:, 0], gi[:, 1], gi[:, 2])
            cur = sdf[idx]
            sdf[idx] = np.where(np.abs(sdf_vals) < np.abs(cur), sdf_vals, cur)
    return sdf


def mesh_and_stl(sdf, voxel, bounds, out_stl):
    from skimage import measure
    import trimesh
    verts, faces, _n, _v = measure.marching_cubes(sdf, level=0.0)
    verts_m = verts * voxel - bounds
    mesh = trimesh.Trimesh(vertices=verts_m, faces=faces, process=False)
    # Real HL1 depth is uint16 mm (quantized to 1 mm), which can leave small holes in the
    # marching-cubes mesh. Close them so the exported STL is watertight (also safe for float data).
    try:
        import trimesh.repair as _repair
        _repair.fill_holes(mesh)
    except Exception:
        pass
    watertight = bool(mesh.is_watertight)
    if not watertight:
        # Robust closing for uint16 mm quantized depth (real HL1): upsample the SDF 2x
        # (finer ~1.25mm voxel), threshold to occupancy, binary-close (fills the 1 mm
        # quantization boundary holes), keep the largest component, and re-march. The finer
        # voxel reduces the closing's ~1-voxel expansion (better scale accuracy than 2.5mm).
        try:
            import numpy as _np
            from scipy import ndimage as _ndi
            up = 2
            sdf_u = _ndi.zoom(sdf, up, order=1)
            voxel_f = voxel / up
            occ = sdf_u < 0
            occ = _ndi.binary_closing(occ, structure=_ndi.generate_binary_structure(3, 3), iterations=1)
            lab, _n = _ndi.label(occ)
            if _n > 0:
                sizes = _np.bincount(lab.ravel()); sizes[0] = 0
                occ = lab == sizes.argmax()
            sdf2 = _np.where(occ, -1.0, 1.0)
            v2, f2, _n2, _v2 = measure.marching_cubes(sdf2, level=0.0)
            mesh2 = trimesh.Trimesh(vertices=v2 * voxel_f - bounds, faces=f2, process=False)
            if len(mesh2.faces) > 0:
                mesh = mesh2
                watertight = bool(mesh.is_watertight)
        except Exception:
            pass
    watertight = bool(mesh.is_watertight)
    mesh.apply_scale(1000.0)  # m -> mm for STL
    mesh.export(out_stl)
    return mesh, watertight


def run(dataset, out_stl, use_open3d=False, ref_dims=None, shape=(160, 160, 160), voxel=0.0025, bounds=0.16):
    views = load_views(dataset)
    if not views:
        raise SystemExit(f"no views found in {dataset}")
    # density: total back-projected points (across views) / volume-ish metric
    total_pts = sum(int(np.sum(np.isfinite(d) & (d > 0))) * d.shape[0] * d.shape[1] // max(1, d.shape[0] * d.shape[1]) for d, _k, _t in views)
    pts_per_view = [int(np.sum(np.isfinite(d) & (d > 0))) for d, _k, _t in views]
    if use_open3d:
        try:
            import open3d as o3d
            vol = o3d.geometry.TSDFVolume(voxel_length=voxel, voxel_size=2 * bounds, sdf_trunc=0.01)
            for d, K, T in views:
                K3 = np.array([[K[0], 0, K[2]], [0, K[1], K[3]], [0, 0, 1]])
                vol.integrate(d, K3, T)
            mesh = vol.extract_mesh()
            watertight = bool(mesh.is_watertight())
            mesh.scale(1000.0, np.zeros(3))
            mesh.export(out_stl)
            dims = mesh.extents
        except Exception as e:
            print(f"open3d unavailable/failed ({e}); falling back to numpy", file=sys.stderr)
            use_open3d = False
    if not use_open3d:
        sdf = _build_tsdf(views, shape=shape, voxel=voxel, bounds=bounds)
        mesh, watertight = mesh_and_stl(sdf, voxel, bounds, out_stl)
        dims = mesh.extents
    report = {
        "dataset": dataset,
        "n_views": len(views),
        "points_per_view": pts_per_view,
        "total_valid_depth_pixels": int(sum(pts_per_view)),
        "watertight": watertight,
        "stl_extents_mm": [float(x) for x in dims],
        "stl": out_stl,
        "backend": "open3d" if use_open3d else "numpy",
    }
    if ref_dims is not None:
        ref = np.asarray(ref_dims, dtype=np.float64)
        report["ref_dims_mm"] = ref.tolist()
        report["dimension_error_mm"] = [float(abs(dims[i] - ref[i])) for i in range(3)]
    rep_path = out_stl + "_report.json"
    with open(rep_path, "w") as f:
        json.dump(report, f, indent=2)
    print(json.dumps(report, indent=2))
    return report


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--open3d", action="store_true")
    ap.add_argument("--ref-dims", default=None, help="expected mesh extents in mm 'dx,dy,dz'")
    a = ap.parse_args()
    ref = [float(x) for x in a.ref_dims.split(",")] if a.ref_dims else None
    run(a.dataset, a.out, use_open3d=a.open3d, ref_dims=ref)
