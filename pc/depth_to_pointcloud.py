"""HL1 depth frame -> point cloud (PC side: Python + numpy; Open3D optional).

HoloLens 1 Research Mode depth (HoloLensForCV) is ToF in millimetres, available as
short-throw (near) and long-throw (far). This back-projects a depth map + camera
intrinsics into points (meters, camera frame), optionally applies a camera-to-world
pose, and writes .ply (or .npy). Invalid/zero depth is dropped.

Open3D is used on the real PC for .pcd/viz/algos, but the core math is numpy so it
runs anywhere (note: open3d 0.20 SIGILLs on non-AVX CPUs like this dev host).
"""
import json
import numpy as np


def back_project(depth, intrinsics, depth_unit="mm"):
    """depth: 2D (H,W). intrinsics: (fx,fy,cx,cy) px. Returns (N,3) meters, camera frame."""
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


def apply_pose(pts, pose):
    """Apply a 4x4 camera-to-world transform (meters) to an (N,3) array."""
    T = np.asarray(pose, dtype=np.float64)
    return (T[:3, :3] @ np.asarray(pts).T).T + T[:3, 3]


def save_ply(path, pts):
    """Minimal binary little-endian .ply writer (no open3d needed)."""
    pts = np.asarray(pts, dtype=np.float32)
    header = ("ply\nformat binary_little_endian 1.0\n"
             f"element vertex {len(pts)}\n"
             "property float x\nproperty float y\nproperty float z\n"
             "end_header\n").encode()
    with open(path, "wb") as f:
        f.write(header)
        f.write(pts.tobytes())


def to_open3d(pts):
    """Optional: wrap points in an Open3D PointCloud (imports open3d lazily)."""
    import open3d as o3d  # may SIGILL on non-AVX hosts
    pcd = o3d.geometry.PointCloud()
    pcd.points = o3d.utility.Vector3dVector(np.asarray(pts, dtype=np.float64))
    return pcd


def _read_png(path):
    import cv2
    img = cv2.imread(path, cv2.IMREAD_UNCHANGED)
    if img is None:
        raise SystemExit(f"cannot read {path}")
    return img


def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("depth", help=".npy (--depth-unit) or 16-bit PNG (mm)")
    ap.add_argument("--intrinsics", required=True, help="JSON {fx,fy,cx,cy}")
    ap.add_argument("--pose", default=None, help="JSON 4x4 camera-to-world (meters)")
    ap.add_argument("--depth-unit", default="mm", choices=["mm", "m"])
    ap.add_argument("--out", required=True)
    ap.add_argument("--format", default="ply", choices=["ply", "npy"])
    a = ap.parse_args()
    depth = np.load(a.depth) if a.depth.endswith(".npy") else _read_png(a.depth)
    intr = json.load(open(a.intrinsics))
    pose = json.load(open(a.pose)) if a.pose else None
    pts = back_project(depth, (intr["fx"], intr["fy"], intr["cx"], intr["cy"]), a.depth_unit)
    if pose is not None:
        pts = apply_pose(pts, pose)
    if a.format == "npy":
        np.save(a.out, pts)
    else:
        save_ply(a.out, pts)
    print(f"wrote {a.out}: {len(pts)} points")


if __name__ == "__main__":
    main()
