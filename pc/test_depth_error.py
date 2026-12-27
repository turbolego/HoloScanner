"""M2 synthetic prep: flat targets at known distances with simulated bias/scale/noise;
fit a correction and verify it reduces error. (Real M2 needs the HL1 device.)

Run: cd pc && <venv>/bin/python test_depth_error.py
"""
import numpy as np
import depth_error as de


def test_flat_target_correction():
    # simulate measured = true*1.02 + 5 (mm) + noise, flat targets at 0.5/1.0/1.5 m
    true_dists = [500, 1000, 1500]
    measured, truth = [], []
    rng = np.random.default_rng(0)
    for D in true_dists:
        t = np.full((80, 100), D, dtype=np.float32)
        d = np.clip(t * 1.02 + 5 + rng.normal(0, 3, t.shape).astype(np.float32), 0, None)
        d.flat[rng.choice(80 * 100, 20, replace=False)] = 0  # invalid holes in measured
        measured.append(d); truth.append(t)
    m = np.concatenate(measured).ravel()
    t = np.concatenate(truth).ravel()
    before = de.error_stats(m, t)
    a, b = de.fit_correction(m, t)
    after = de.error_stats(de.apply_correction(m, a, b), t)
    assert before["rmse"] is not None and after["rmse"] is not None
    assert after["rmse"] < before["rmse"] * 0.5, f"rmse not reduced: {before['rmse']} -> {after['rmse']}"
    assert abs(a - 1 / 1.02) < 0.02, f"scale a={a} != ~{1/1.02:.4f}"
    assert abs(b - (-5 / 1.02)) < 1.0, f"offset b={b} != ~{-5/1.02:.2f}"
    print(f"PASS depth_error: bias={before['bias']:.2f}mm rmse={before['rmse']:.2f}mm -> "
          f"a={a:.4f} b={b:.2f}, rmse={after['rmse']:.2f}mm")


if __name__ == "__main__":
    test_flat_target_correction()
    print("ALL M2 SYNTHETIC DEPTH-ERROR TESTS PASSED (prep; real M2 needs device)")
