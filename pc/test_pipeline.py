"""Synthetic tests for the PC-side port (no device; numpy + cv2; open3d optional).

Run: cd pc && <venv>/bin/python test_pipeline.py
Covers: depth->points back-projection (plane geometry, point count, plane fit, pose)
and ArUco detection via the stream-agnostic probe.
"""
import numpy as np
import numpy.linalg as la
import depth_to_pointcloud as d2p
import aruco_probe as ap
import make_synthetic as ms


def test_depth_plane():
    depth = ms.make_depth_plane()  # plane at 1.0 m = 1000 mm, ~2% invalid
    intr = (500, 500, 320, 240)
    pts = d2p.back_project(depth, intr)
    valid = int(np.sum(np.isfinite(depth / 1000.0) & (depth > 0)))
    assert len(pts) == valid, f"point count {len(pts)} != valid {valid}"
    assert np.allclose(pts[:, 2], 1.0, atol=1e-9), "z not 1.0 m"
    assert pts[:, 0].std() > 0.1 and pts[:, 1].std() > 0.1, "x/y spread too small"
    A = np.stack([pts[:, 0], pts[:, 1], np.ones(len(pts))], 1)
    coef, *_ = la.lstsq(A, pts[:, 2], rcond=None)
    resid = float(np.abs(pts[:, 2] - A @ coef).max())
    assert resid < 1e-9, f"plane fit residual {resid}"
    print(f"PASS depth_plane (numpy): {len(pts)} pts, z=1.0m, plane residual={resid:.2e}")
    pose = np.eye(4); pose[0, 3] = 0.5
    pts2 = d2p.apply_pose(pts, pose)
    assert np.allclose(pts2[:, 0] - pts[:, 0], 0.5), "pose x-shift failed"
    print("PASS apply_pose: x shifted by 0.5 m")


def test_aruco_detection():
    img, ids = ms.make_aruco_board_image(noise=0.0)
    res = ap.detect_aruco(img)
    assert res["num"] == len(ids), f"detected {res['num']} != {len(ids)}"
    assert set(res["ids"]) == set(ids), f"ids {res['ids']} != {ids}"
    print(f"PASS aruco_detect: {res['num']} markers {sorted(res['ids'])}")
    img2, ids2 = ms.make_aruco_board_image(noise=15.0)
    res2 = ap.detect_aruco(img2)
    print(f"INFO aruco_noisy: {res2['num']}/{len(ids2)} detected at noise=15 (robustness, not a gate)")


if __name__ == "__main__":
    test_depth_plane()
    test_aruco_detection()
    print("ALL PC SYNTHETIC TESTS PASSED (numpy + cv2; open3d optional)")
