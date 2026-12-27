#!/usr/bin/env bash
# Phase 6 reproducible workflow (numpy default; Open3D optional).
# Usage:
#   ./run_workflow.sh synthetic            # generate a synthetic dataset + run the pipeline (regression)
#   ./run_workflow.sh real <dataset> <out.stl> [ref_dx,ref_dy,ref_dz]   # run the pipeline on a real dataset
# Real datasets are produced by: HL1 capture app -> receiver_save.py (saves raw captures),
# then: ./run_workflow.sh real <dataset> <out.stl>
set -euo pipefail
cd "$(dirname "$0")"
PY=${PY:-../.venv-pc3/bin/python}
if [ "${1:-}" = "synthetic" ]; then
  DS=${DS:-/tmp/holoscanner_synth}
  echo "[1/2] generating synthetic dataset -> $DS"
  "$PY" make_dataset.py --out "$DS" --views 24 --radius-mm 50 --distance-m 0.30
  echo "[2/2] running pipeline -> sphere.stl (+ _report.json)"
  "$PY" pipeline.py --dataset "$DS" --out sphere.stl --ref-dims 100,100,100
  echo "done: sphere.stl + sphere.stl_report.json"
else
  DS=${2:?usage: run_workflow.sh real <dataset> <out.stl> [ref_dx,ref_dy,ref_dz]}
  OUT=${3:?usage: run_workflow.sh real <dataset> <out.stl> [ref_dx,ref_dy,ref_dz]}
  REF=${4:-}
  echo "running pipeline on $DS -> $OUT ${REF:+--ref-dims $REF}"
  "$PY" pipeline.py --dataset "$DS" --out "$OUT" ${REF:+--ref-dims "$REF"}
fi
