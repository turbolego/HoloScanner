"""Phase 6 end-to-end SYNTHETIC regression: make_dataset -> pipeline -> watertight STL (mm) + validation report.

Run: cd pc && env -u PYTHONPATH ../.venv-pc3/bin/python test_workflow.py
No device. Verifies the reproducible workflow produces a watertight, correctly-scaled STL
and a validation report with metrics. Real datasets come from the HL1 receiver (receiver_save.py).
"""
import os
import tempfile

import pipeline
import make_dataset


def test_workflow():
    d = tempfile.mkdtemp()
    ds = os.path.join(d, "ds")
    # generate synthetic dataset (sphere r=50mm -> ~100mm diameter)
    import subprocess, sys
    subprocess.run([sys.executable, "make_dataset.py", "--out", ds, "--views", "24",
                    "--radius-mm", "50", "--distance-m", "0.30"], check=True,
                   capture_output=True)
    stl = os.path.join(d, "sphere.stl")
    rep = pipeline.run(ds, stl, ref_dims=[100, 100, 100])
    assert os.path.getsize(stl) > 0, "STL empty"
    assert rep["watertight"], "mesh not watertight"
    dims = rep["stl_extents_mm"]
    dia = max(dims)
    assert abs(dia - 100.0) < 8.0, f"STL diameter {dia:.1f}mm != ~100mm"
    assert "dimension_error_mm" in rep, "missing dimension error vs ref"
    print(f"PASS workflow_e2e: watertight={rep['watertight']}, diameter={dia:.1f}mm (~100), "
          f"dims={ [round(x,1) for x in dims] }, report={os.path.basename(stl)}_report.json")


if __name__ == "__main__":
    test_workflow()
    print("ALL PHASE-6 WORKFLOW SYNTHETIC TESTS PASSED (synthetic; real needs device)")
