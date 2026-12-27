"""HL1 capture receiver (Ubuntu/Linux): ingest streamed depth+intrinsics+pose and SAVE RAW
captures (depth_mm.npy + intrinsics.json + pose.npy per frame) so reconstruction can be
repeated without rescanning. Reuses the M1 stream_receiver protocol.

Protocol (client -> server): 4-byte BE length, JSON header {width,height,fx,fy,cx,cy,
depth_unit, pose?(4x4 cam->world m)}, then width*height uint16 LE depth mm.
Server replies JSON {saved, out, points, error}.

Run: python receiver_save.py --port 5555 --dataset <dir>
Then the HL1 capture app streams frames; each is saved as <dir>/frame_XXXX/.
"""
import argparse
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
        c = sock.recv(n - len(buf))
        if not c:
            raise ConnectionError("closed early")
        buf += c
    return buf


def handle(conn, dataset, counter):
    try:
        ln = struct.unpack(">I", _recv_exact(conn, 4))[0]
        header = json.loads(_recv_exact(conn, ln))
        w, h = header["width"], header["height"]
        depth_mm = np.frombuffer(_recv_exact(conn, w * h * 2), dtype="<u2").reshape(h, w)
        intr = {"fx": header["fx"], "fy": header["fy"], "cx": header["cx"], "cy": header["cy"]}
        pose = np.array(header.get("pose", np.eye(4)), dtype=np.float64)
        with counter["lock"]:
            counter["n"] += 1
            idx = counter["n"]
        vdir = os.path.join(dataset, f"frame_{idx:04d}")
        os.makedirs(vdir, exist_ok=True)
        np.save(os.path.join(vdir, "depth.npy"), depth_mm)  # uint16 mm (real HL1 protocol)
        with open(os.path.join(vdir, "intrinsics.json"), "w") as f:
            json.dump(dict(intr, unit="mm"), f)
        np.save(os.path.join(vdir, "pose.npy"), pose)
        # also a point cloud for convenience (M1 style)
        pts = d2p.back_project(depth_mm, (intr["fx"], intr["fy"], intr["cx"], intr["cy"]), "mm")
        pts = d2p.apply_pose(pts, pose)
        d2p.save_ply(os.path.join(vdir, "points.ply"), pts)
        resp = {"saved": vdir, "points": int(len(pts))}
    except Exception as e:
        resp = {"error": str(e)}
    conn.sendall(json.dumps(resp).encode())
    conn.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=5555)
    ap.add_argument("--dataset", required=True)
    a = ap.parse_args()
    os.makedirs(a.dataset, exist_ok=True)
    counter = {"n": 0, "lock": threading.Lock()}
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", a.port))
    srv.listen(8)
    print(f"receiver_save listening on :{a.port} -> {a.dataset}")
    while True:
        conn, _ = srv.accept()
        threading.Thread(target=handle, args=(conn, a.dataset, counter), daemon=True).start()


if __name__ == "__main__":
    main()
