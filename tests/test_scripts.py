"""Phase II ZERO script tests: manifest into scripts, end to end.

Subprocess-level, stdlib only, synthetic: no timing or physical run.
"""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / "scripts"


def run_script(name, *args):
    return subprocess.run([sys.executable, str(SCRIPTS / name), *args],
                          capture_output=True, text=True)


class ManifestScriptsTest(unittest.TestCase):
    def make(self, tmp, name="gemm-f32-1024", threads="8",
             hardware="ryzen-7-3800x"):
        out = Path(tmp, f"{name}.json")
        proc = run_script(
            "make_manifest.py", "--name", name, "--workload", "gemm-f32",
            "--hardware-id", hardware, "--param", "m=1024", "--param",
            "n=1024", "--param", "k=1024", "--param", f"threads={threads}",
            "--out", str(out))
        self.assertEqual(proc.returncode, 0, proc.stderr)
        return out, json.loads(proc.stdout)

    def test_make_check_run_roundtrip(self):
        with tempfile.TemporaryDirectory() as tmp:
            manifest, made = self.make(tmp)
            self.assertTrue(manifest.exists())
            self.assertEqual(len(made["hash"]), 32)

            proc = run_script("check_manifest.py", str(manifest), "--json")
            self.assertEqual(proc.returncode, 0, proc.stderr)
            checked = json.loads(proc.stdout)
            self.assertTrue(checked["valid"])
            self.assertEqual(checked["hash"], made["hash"])

            result_path = Path(tmp, "result.json")
            proc = run_script("run_synthetic.py", "--manifest",
                              str(manifest), "--hardware-id",
                              "ryzen-7-3800x", "--out", str(result_path))
            self.assertEqual(proc.returncode, 0, proc.stderr)
            result = json.loads(result_path.read_text())
            self.assertTrue(result["synthetic"])
            self.assertIsNone(result["metric_value"])
            self.assertEqual(result["manifest_hash"], made["hash"])
            self.assertEqual(result["manifest"]["params"]["threads"], 8)

    def test_invalid_manifest_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp, "bad.json")
            proc = run_script("make_manifest.py", "--name", "x",
                              "--workload", "gemm-f32", "--hardware-id",
                              "ryzen-7-3800x", "--metric", "bogus",
                              "--out", str(out))
            self.assertEqual(proc.returncode, 1)
            self.assertFalse(out.exists())

    def test_compare_not_comparable_exit_2(self):
        with tempfile.TemporaryDirectory() as tmp:
            a, _ = self.make(tmp, "a", threads="8")
            b, _ = self.make(tmp, "b", threads="4")
            proc = run_script("check_manifest.py", str(a), str(b), "--json")
            self.assertEqual(proc.returncode, 2)
            verdict = json.loads(proc.stdout)
            self.assertFalse(verdict["comparable"])
            self.assertTrue(any("threads" in r for r in verdict["reasons"]))

    def test_compare_comparable(self):
        with tempfile.TemporaryDirectory() as tmp:
            a, _ = self.make(tmp, "a")
            b, _ = self.make(tmp, "b")
            proc = run_script("check_manifest.py", str(a), str(b))
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertIn("comparable", proc.stdout)

    def test_run_refuses_hardware_mismatch(self):
        with tempfile.TemporaryDirectory() as tmp:
            manifest, _ = self.make(tmp)
            proc = run_script("run_synthetic.py", "--manifest",
                              str(manifest), "--hardware-id",
                              "some-other-cpu", "--out",
                              str(Path(tmp, "result.json")))
            self.assertEqual(proc.returncode, 1)
            self.assertIn("hardware mismatch", proc.stderr)

    def test_run_refuses_missing_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            proc = run_script("run_synthetic.py", "--manifest",
                              str(Path(tmp, "nope.json")), "--hardware-id",
                              "ryzen-7-3800x", "--out",
                              str(Path(tmp, "result.json")))
            self.assertEqual(proc.returncode, 1)


if __name__ == "__main__":
    unittest.main()
