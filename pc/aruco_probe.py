"""R2 probe: detect ArUco markers in a grayscale image (IR-reflectivity OR visible-light).

The detector is stream-agnostic: it takes a grayscale image. On device, feed it the
HoloLens 1 IR-reflectivity stream (ShortThrowToFReflectivity / LongThrowToFReflectivity)
OR the visible-light stream (VisibleLight*) and report which yields markers. The real
IR-vs-visible determination needs the device (R3); this module encodes the probe logic.

Optionally solves a per-marker pose (assumes a square marker of --marker-size meters).
"""
import numpy as np
import cv2

DICT = cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_6X6_1000)


def detect_aruco(gray, intrinsics=None, marker_size=0.01, detect_params=None):
    gray = np.asarray(gray, dtype=np.uint8)
    if hasattr(cv2.aruco, "ArucoDetector"):  # OpenCV >= 5 class API
        if detect_params is None:
            detect_params = cv2.aruco.DetectorParameters()
        _det = cv2.aruco.ArucoDetector(DICT, detect_params)
        corners, ids, _rej = _det.detectMarkers(gray)
    else:  # OpenCV 4.x
        if detect_params is None:
            detect_params = cv2.aruco.DetectorParameters.create()
        corners, ids, _rej = cv2.aruco.detectMarkers(DICT, gray, detect_params)
    out = {"num": 0 if ids is None else len(ids),
           "ids": [] if ids is None else ids.flatten().tolist(),
           "corners": []}
    if ids is not None:
        for c, i in zip(corners, ids.flatten()):
            out["corners"].append({"id": int(i), "corners": c.reshape(-1, 2).tolist()})
    if intrinsics is not None and ids is not None and len(ids) > 0:
        fx, fy, cx, cy = intrinsics
        K = np.array([[fx, 0, cx], [0, fy, cy], [0, 0, 1]], dtype=np.float64)
        obj = np.array([[-.5, -.5, 0], [.5, -.5, 0], [.5, .5, 0], [-.5, .5, 0]], np.float64) * marker_size
        poses = []
        for c, i in zip(corners, ids.flatten()):
            ok, rvec, tvec = cv2.solvePnP(obj, c.reshape(-1, 2).astype(np.float64), K, None)
            poses.append({"id": int(i), "ok": bool(ok),
                          "rvec": None if rvec is None else rvec.ravel().tolist(),
                          "tvec": None if tvec is None else tvec.ravel().tolist()})
        out["poses"] = poses
    return out
