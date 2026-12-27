"""Generate a SYNTHETIC capture dataset (raw captures) for testing/reproducing the pipeline.

Writes <out>/view_XXXX/depth_mm.npy (uint16 mm, 0=invalid), intrinsics.json, pose.npy
(4x4 cam->world). No device — synthetic geometry (default: a sphere). The real capture
side (HL1 app -> receiver_save.py) produces the same layout, so the pipeline is identical.

Run: python make_dataset.py --out <dir> --views 24 --radius-mm 50 --distance-m 0.30
"""
import argparse
import json
import os

import numpy as np


def _sphere_depth(h, w, K, T, radius_m, n_pts=4000, seed=0):
    rng = np.random.default_rng(seed)
    dirs = rng.normal(size=(n_pts, 3)); dirs /= np.linalg.norm(dirs, axis=1, keepdims=True)
    C = T[:3, 3]; R = T[:3, :3]
    fx, fy, cx, cy = K
    jj, ii = np.meshgrid(np.arange(w), np.arange(h), indexing="xy")
    d_cam = np.stack([(jj - cx) / fx, (ii - cy) / fy, np.ones_like(jj, dtype=float)], axis=-1)
    d_world = np.einsum("ij,hwj->hwi", R, d_cam)
    d_world /= np.linalg.norm(d_world, axis=-1, keepdims=True)
    Cd = np.einsum("hwi,i->hw", d_world, C); C2 = float(C @ C)
    disc = Cd**2 - (C2 - radius_m**2)
    valid = disc >= 0
    t = np.where(valid, -Cd + np.sqrt(np.maximum(disc, 0)), np.nan)
    depth = np.where(valid & (t > 0), t, 0.0)
    depth[~valid | ~(t > 0)] = 0.0
    return depth  # meters


def _views(n, h, w, K, radius_m, distance_m, seed0=0):
    out = []
    for k in range(n):
        az = 2 * np.pi * k / n
        C = np.array([distance_m * np.sin(az), 0.0, distance_m * np.cos(az)])
        f = -C / np.linalg.norm(C)
        up = np.array([0, 1, 0])
        r = np.cross(up, f); r /= np.linalg.norm(r)
        u = np.cross(f, r)
        R = np.stack([r, u, f], axis=1)
        T = np.eye(4); T[:3, :3] = R; T[:3, 3] = C
        depth_m = _sphere_depth(h, w, K, T, radius_m, seed=seed0 + k)
        out.append((depth_m, K, T))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--views", type=int, default=24)
    ap.add_argument("--h", type=int, default=160)
    ap.add_argument("--w", type=int, default=120)
    ap.add_argument("--radius-mm", type=float, default=50.0)
    ap.add_argument("--distance-m", type=float, default=0.30)
    ap.add_argument("--fx", type=float, default=300.0)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    K = (a.fx, a.fx, a.w / 2, a.h / 2)
    views = _views(a.views, a.h, a.w, K, a.radius_mm / 1000.0, a.distance_m)
    for i, (depth_m, _K, T) in enumerate(views):
        vdir = os.path.join(a.out, f"view_{i:04d}")
        os.makedirs(vdir, exist_ok=True)
        np.save(os.path.join(vdir, "depth.npy"), depth_m.astype(np.float64))  # meters (no rounding)
        with open(os.path.join(vdir, "intrinsics.json"), "w") as f:
            json.dump({"fx": K[0], "fy": K[1], "cx": K[2], "cy": K[3], "unit": "m"}, f)
        np.save(os.path.join(vdir, "pose.npy"), T)
    print(f"wrote {a.views} views -> {a.out} (sphere r={a.radius_mm}mm, d={a.distance_m}m)")


if __name__ == "__main__":
    main()
