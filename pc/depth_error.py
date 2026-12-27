"""M2 PC logic: measure depth error against flat targets (known distances) and fit a
correction. Real M2 needs the HL1 device to capture flat targets at known distances;
this is the PC-side correction logic (synthetic tests use simulated flat targets).

Given per-pixel measured depth (mm) and the known true depth (mm) from flat targets at
multiple distances, fit a linear correction corrected = a*measured + b (least squares)
and report error stats (median bias, RMSE).
"""
import numpy as np


def valid_mask(measured_mm, true_mm=None):
    d = np.asarray(measured_mm, dtype=np.float64)
    m = np.isfinite(d) & (d > 0)
    if true_mm is not None:
        t = np.asarray(true_mm, dtype=np.float64)
        m &= np.isfinite(t) & (t > 0)
    return m


def error_stats(measured_mm, true_mm):
    m = valid_mask(measured_mm, true_mm)
    if not np.any(m):
        return {"n": 0, "bias": None, "rmse": None}
    e = np.asarray(measured_mm, dtype=np.float64)[m] - np.asarray(true_mm, dtype=np.float64)[m]
    return {"n": int(m.sum()), "bias": float(np.median(e)), "rmse": float(np.sqrt(np.mean(e * e)))}


def fit_correction(measured_mm, true_mm):
    """Least squares: true ~= a*measured + b. Returns (a, b). Single distance -> offset only."""
    m = valid_mask(measured_mm, true_mm)
    x = np.asarray(measured_mm, dtype=np.float64)[m]
    y = np.asarray(true_mm, dtype=np.float64)[m]
    if len(x) < 2 or np.allclose(x, x[0]):
        return 1.0, float(np.median(y - x)) if len(x) else 0.0
    A = np.stack([x, np.ones_like(x)], 1)
    (a, b), *_ = np.linalg.lstsq(A, y, rcond=None)
    return float(a), float(b)


def apply_correction(depth_mm, a, b):
    return np.asarray(depth_mm, dtype=np.float64) * float(a) + float(b)
