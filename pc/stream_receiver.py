"""PC ingest: receive a streamed HL1 depth frame + calibration and write a point cloud.

Protocol (length-prefixed JSON header + raw uint16 LE depth in mm, then the PC replies
with a JSON result):
  client -> 4-byte BE length, JSON header {width,height,fx,fy,cx,cy,depth_unit,
            pose?(4x4 cam->world m), out?(filename)}, then width*height uint16 LE depth mm
  server -> JSON result {points, z_min, z_max, out} or {error}

This is the PC half of Milestone 1 ("record one depth frame with calibration and view
it as a point cloud on the PC"). The headset half (HL1 x86 capture via HoloLensForCV)
must produce this frame+calibration and stream it; that needs the Windows HL1 toolchain
+ a physical HoloLens 1 (not available here — see docs/PORT-PLAN.md).
"""
import json
import os
import socket
import struct
import threading

import numpy as np

import depth_to_pointcloud as d2p


def _recv_exact(sock, n):
    buf = b""
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("connection closed early")
        buf += chunk
    return buf


def _recv_until_eof(sock):
    buf = b""
    while True:
        chunk = sock.recv(65536)
        if not chunk:
            break
        buf += chunk
    return buf


def process_frame(depth_mm, intrinsics, pose, out_ply):
    """Back-project a depth (mm) + intrinsics (fx,fy,cx,cy) + optional pose -> .ply."""
    pts = d2p.back_project(depth_mm, intrinsics, "mm")
    if pose is not None:
        pts = d2p.apply_pose(pts, pose)
    d2p.save_ply(out_ply, pts)
    return {"points": int(len(pts)),
            "z_min": float(pts[:, 2].min()) if len(pts) else None,
            "z_max": float(pts[:, 2].max()) if len(pts) else None,
            "out": out_ply}


def _handle(conn, out_dir):
    try:
        ln = struct.unpack(">I", _recv_exact(conn, 4))[0]
        header = json.loads(_recv_exact(conn, ln))
        w, h = int(header["width"]), int(header["height"])
        raw = _recv_exact(conn, w * h * 2)
        depth = np.frombuffer(raw, dtype="<u2").reshape(h, w)
        intrinsics = (header["fx"], header["fy"], header["cx"], header["cy"])
        pose = header.get("pose")
        out_ply = os.path.join(out_dir, header.get("out", "frame.ply"))
        res = process_frame(depth, intrinsics, pose, out_ply)
        conn.sendall(json.dumps(res).encode())
    except Exception as e:  # noqa: BLE001
        try:
            conn.sendall(json.dumps({"error": str(e)}).encode())
        except Exception:
            pass
    finally:
        conn.close()


def serve(host="127.0.0.1", port=0, out_dir="."):
    """Start a receiver thread; return (listening_socket, port)."""
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    srv.listen(8)
    actual = srv.getsockname()[1]

    def loop():
        while True:
            try:
                conn, _ = srv.accept()
            except OSError:
                return
            threading.Thread(target=_handle, args=(conn, out_dir), daemon=True).start()

    threading.Thread(target=loop, daemon=True).start()
    return srv, actual


def send_frame(host, port, depth_mm, intrinsics, pose=None, out_name="frame.ply", retries=40):
    """Synthetic 'headset' client: send a depth frame + calibration, return the result."""
    header = {"width": int(depth_mm.shape[1]), "height": int(depth_mm.shape[0]),
              "fx": float(intrinsics[0]), "fy": float(intrinsics[1]),
              "cx": float(intrinsics[2]), "cy": float(intrinsics[3]),
              "depth_unit": "mm", "out": out_name}
    if pose is not None:
        header["pose"] = pose
    hdr = json.dumps(header).encode()
    payload = np.asarray(depth_mm).astype("<u2").tobytes()
    last = None
    for _ in range(retries):
        try:
            with socket.create_connection((host, port), timeout=5) as s:
                s.sendall(struct.pack(">I", len(hdr)) + hdr + payload)
                res = json.loads(_recv_until_eof(s))
                return res
        except OSError as e:
            last = e
    raise RuntimeError(f"could not reach receiver: {last}")
