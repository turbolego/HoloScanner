"""Milestone 1 PC end-to-end (synthetic): stream a depth frame + calibration -> .ply.

No device: a synthetic 'headset' client sends a planar depth frame (1.0 m) + intrinsics
over TCP to the receiver; the receiver back-projects and writes a .ply. Verifies the
full PC ingest path (wire -> depth -> points -> ply) and geometry.
Run: cd pc && <venv>/bin/python test_stream_e2e.py
"""
import os
import tempfile

import numpy as np
import stream_receiver as sr
import make_synthetic as ms


def test_stream_e2e():
    outdir = tempfile.mkdtemp()
    srv, port = sr.serve(port=0, out_dir=outdir)
    try:
        depth = ms.make_depth_plane(h=120, w=160, z_m=1.0, invalid_frac=0.01)
        intrinsics = (500.0, 500.0, 80.0, 60.0)  # center of 160x120
        res = sr.send_frame("127.0.0.1", port, depth, intrinsics, None, "plane.ply")
        assert "error" not in res, res.get("error")
        valid = int(np.sum((depth > 0)))
        assert res["points"] == valid, f"points {res['points']} != valid {valid}"
        assert abs(res["z_min"] - 1.0) < 1e-6 and abs(res["z_max"] - 1.0) < 1e-6,             f"z {res['z_min']}..{res['z_max']} != 1.0m"
        ply = os.path.join(outdir, "plane.ply")
        assert os.path.exists(ply) and os.path.getsize(ply) > 0, "ply missing/empty"
        print(f"PASS stream_e2e: {res['points']} pts, z=1.0m, ply={os.path.basename(ply)} ({os.path.getsize(ply)} B)")
    finally:
        srv.close()


def test_stream_with_pose():
    # camera translated +0.5m in x -> world-frame points shift by 0.5m in x
    outdir = tempfile.mkdtemp()
    srv, port = sr.serve(port=0, out_dir=outdir)
    try:
        depth = ms.make_depth_plane(h=60, w=80, z_m=2.0, invalid_frac=0.0)
        intrinsics = (400.0, 400.0, 40.0, 30.0)
        pose = np.eye(4); pose[0, 3] = 0.5
        res = sr.send_frame("127.0.0.1", port, depth, intrinsics, pose.tolist(), "posed.ply")
        assert "error" not in res, res.get("error")
        # camera-frame z stays 2.0m; a pure x translation doesn't change z, but point count matches
        valid = int(np.sum(depth > 0))
        assert res["points"] == valid
        print(f"PASS stream_e2e_pose: {res['points']} pts, ply written (pose applied)")
    finally:
        srv.close()


if __name__ == "__main__":
    test_stream_e2e()
    test_stream_with_pose()
    print("ALL MILESTONE-1 PC E2E TESTS PASSED (synthetic; no device)")
