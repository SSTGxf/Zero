#!/usr/bin/env python3
"""Manifest-gated synthetic ZERO run (Phase II).

A result without a manifest is an anecdote, so this script refuses to
run without a valid manifest, refuses a hardware-id mismatch, and embeds
the manifest plus its canonical hash in the result. The workload is a
deterministic synthetic checksum: no timing, no measured metric, no
physical benchmark. ``metric_value`` is null by design; a physical run
under an explicitly authorised benchmark fills it in later.

Exit codes: 0 ok, 1 invalid manifest / hardware mismatch / unreadable.

Example:
  python scripts/run_synthetic.py --manifest build/gemm-f32-1024.json \
      --hardware-id ryzen-7-3800x --out build/result.json
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from dataclasses import asdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from zero_bench import Manifest


def synthetic_checksum(manifest: Manifest) -> str:
    """Deterministic stand-in workload: hash of the canonical manifest
    repeated measure_iters times. Proves plumbing, measures nothing."""
    h = hashlib.sha256()
    for _ in range(manifest.measure_iters):
        h.update(manifest.canonical().encode())
    return h.hexdigest()[:32]


def run(manifest_path: Path, hardware_id: str, out_path: Path) -> dict:
    manifest = Manifest.from_json(manifest_path.read_text(encoding="utf-8"))
    errors = manifest.validate()
    if errors:
        raise ValueError("invalid manifest: " + "; ".join(errors))
    if hardware_id != manifest.hardware_id:
        raise ValueError(
            f"hardware mismatch: manifest is for {manifest.hardware_id!r}, "
            f"run requested on {hardware_id!r}; cross-machine results are "
            "not comparable")
    result = {
        "schema": "zero-bench-result/v1",
        "synthetic": True,
        "manifest": asdict(manifest),
        "manifest_hash": manifest.hash(),
        "metric": manifest.metric,
        "metric_value": None,
        "checksum": synthetic_checksum(manifest),
        "note": "synthetic checksum only; no timing or physical "
                "benchmark was run",
    }
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n",
                        encoding="utf-8")
    return result


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--manifest", required=True)
    p.add_argument("--hardware-id", required=True)
    p.add_argument("--out", required=True)
    args = p.parse_args(argv)
    try:
        result = run(Path(args.manifest), args.hardware_id, Path(args.out))
    except (OSError, ValueError, TypeError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    print(json.dumps({"result": args.out,
                      "manifest_hash": result["manifest_hash"],
                      "checksum": result["checksum"],
                      "metric_value": None}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
