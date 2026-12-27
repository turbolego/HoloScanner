"""Synthetic data for PC-side port tests (no HoloLens device needed).

Generates a HL1-style ToF depth plane (mm) and a synthetic ArUco board image.
The ArUco probe is stream-agnostic (grayscale), so the same board image stands in
for either the IR-reflectivity or the visible-light stream; the real IR-vs-visible
determination needs the device (see docs/RESEARCH-R1-R4.md, R2/R3).
"""
import numpy as np
import cv2


def make_depth_plane(h=480, w=640, fx=500, fy=500, cx=320, cy=240,
                    z_m=1.0, invalid_frac=0.02, seed=0):
    """Fronto-parallel plane at z_m meters, returned as depth in millimetres."""
    depth = np.full((h, w), z_m * 1000.0, dtype=np.float32)
    rng = np.random.default_rng(seed)
    n = int(h * w * invalid_frac)
    if n:
        depth.flat[rng.choice(h * w, n, replace=False)] = 0
    return depth


def make_aruco_board_image(h=480, w=640, grid=(2, 2), marker=80, margin=None,
                          dictionary=None, noise=0.0, seed=0):
    """Render a grid of ArUco markers on a grey canvas. Returns (image, ids)."""
    if dictionary is None:
        dictionary = cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_6X6_1000)
    if margin is None:
        margin = max(0, (min(h, w) - max(grid) * marker) // 3)
    img = np.full((h, w), 128, np.uint8)
    rows, cols = grid
    cell = marker * 2  # gap equal to marker size so markers don't touch
    x0 = (w - cols * cell) // 2
    y0 = (h - rows * cell) // 2
    ids = []
    for r in range(rows):
        for c in range(cols):
            mid = r * cols + c
            m = cv2.aruco.generateImageMarker(dictionary, mid, marker, borderBits=1)
            y, x = y0 + r * cell, x0 + c * cell
            img[y:y + marker, x:x + marker] = m
            ids.append(mid)
    if noise > 0:
        rng = np.random.default_rng(seed)
        img = np.clip(img.astype(np.int16) + rng.normal(0, noise, img.shape), 0, 255).astype(np.uint8)
    return img, ids
