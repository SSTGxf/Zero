#!/usr/bin/env python3
"""Create a ZERO benchmark manifest (Phase II: manifest into scripts).

Writes a validated manifest JSON and prints its canonical hash. Refuses
to write an invalid manifest. Records intent/identity only; runs and
measures nothing.

Example:
  python scripts/make_manifest.py --name gemm-f32-1024 --workload gemm-f32 \
      --hardware-id ryzen-7-3800x --param m=1024 --param n=1024 \
      --param k=1024 --param threads=8 --out build/gemm-f32-1024.json
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from zero_bench import Manifest


def parse_param(text: str) -> tuple[str, object]:
    key, _, value = text.partition("=")
    if not key or not value:
        raise argparse.ArgumentTypeError(f"param must be key=value: {text!r}")
    for cast in (int, float):
        try:
            return key, cast(value)
        except ValueError:
            continue
    return key, value


def build_manifest(args) -> Manifest:
    return Manifest(
        name=args.name, workload=args.workload,
        hardware_id=args.hardware_id,
        params=dict(args.param or []), seed=args.seed,
        warmup_iters=args.warmup, measure_iters=args.measure,
        metric=args.metric, higher_is_better=not args.lower_is_better,
        version=args.version)


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--name", required=True)
    p.add_argument("--workload", required=True)
    p.add_argument("--hardware-id", required=True)
    p.add_argument("--param", action="append", type=parse_param, default=[])
    p.add_argument("--seed", type=int, default=0)
    p.add_argument("--warmup", type=int, default=1)
    p.add_argument("--measure", type=int, default=5)
    p.add_argument("--metric", default="gflops")
    p.add_argument("--lower-is-better", action="store_true")
    p.add_argument("--version", default="0.1.0")
    p.add_argument("--out", required=True)
    args = p.parse_args(argv)

    manifest = build_manifest(args)
    errors = manifest.validate()
    if errors:
        for e in errors:
            print(f"invalid manifest: {e}", file=sys.stderr)
        return 1
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(manifest.to_json(), encoding="utf-8")
    print(json.dumps({"manifest": str(out), "hash": manifest.hash(),
                      "name": manifest.name}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
