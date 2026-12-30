import csv
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / "scripts" / "compare_benchmarks.py"


class BenchmarkComparisonTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.current = Path(tmp.name) / "current.csv"
        self.previous = Path(tmp.name) / "previous.csv"
        self.report = Path(tmp.name) / "report.md"
        self.write_csv(self.previous)
        self.write_csv(self.current)

    def write_csv(self, path, *extra_rows, **overrides):
        row = {
            "case": "stereo",
            "avg_cpu_percent": 2,
            "wall_p99_percent": 5,
            "peak_cpu_percent": 10,
            "latency_ms": 0,
            "overruns": 0,
            **overrides,
        }
        if row["wall_p99_percent"] is None:
            del row["wall_p99_percent"]
        with path.open("w", newline="", encoding="utf-8") as handle:
            writer = csv.DictWriter(handle, fieldnames=row)
            writer.writeheader()
            writer.writerow(row)
            for extra in extra_rows:
                writer.writerow({**row, **extra})

    def compare(self, *args):
        return subprocess.run(
            [sys.executable, SCRIPT, "--current", self.current, "--previous", self.previous,
             "--report", self.report, *args],
            capture_output=True, text=True,
        )

    def test_peak_is_reported_without_failing(self):
        self.write_csv(self.current, peak_cpu_percent=90)
        result = self.compare()
        self.assertEqual(result.returncode, 0, result.stderr)
        report = self.report.read_text(encoding="utf-8")
        self.assertIn("wall P99", report)
        self.assertIn("peak CPU (diagnostic)", report)
        self.assertIn("10.0000 -> 90.0000", report)

    def test_wall_p99_regression_with_unchanged_peak(self):
        self.write_csv(self.current, wall_p99_percent=7.5)
        result = self.compare()
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("wall P99 regression", result.stdout)
        self.assertIn("5.0000 -> 7.5000", result.stdout)

    def test_both_flags_apply_to_wall_p99(self):
        self.write_csv(self.current, wall_p99_percent=7.5, peak_cpu_percent=90)
        for flag in ("--p99-ratio", "--peak-ratio"):
            with self.subTest(flag=flag):
                self.assertEqual(self.compare(flag, "1.50").returncode, 0)
                self.assertEqual(self.compare(flag, "1.49").returncode, 2)

    def test_missing_or_invalid_p99_is_an_input_error(self):
        for path in (self.previous, self.current):
            for value in (None, "", "nan", "inf", -1):
                with self.subTest(path=path, value=value):
                    self.write_csv(path, wall_p99_percent=value)
                    result = self.compare()
                    self.assertEqual(result.returncode, 1)
                    self.assertIn(path.name, result.stderr)
                    self.assertIn("wall_p99_percent", result.stderr)
                    self.assertNotIn("Traceback", result.stderr)
            self.write_csv(path)

    def test_repeated_cases_keep_every_measurement(self):
        self.write_csv(self.current, {"wall_p99_percent": 5, "overruns": 0}, wall_p99_percent=80, overruns=2)
        result = self.compare()
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("stereo (run 1) wall P99 regression", result.stdout)
        self.assertIn("stereo (run 1): overruns increased", result.stdout)
        self.assertIn("stereo (run 2)", result.stdout)
        self.write_csv(self.previous, {"wall_p99_percent": 5, "overruns": 0}, wall_p99_percent=80, overruns=2)
        self.assertEqual(self.compare().returncode, 0)
        self.write_csv(self.current)
        self.assertEqual(self.compare().returncode, 1)

    def test_no_shared_cases(self):
        self.write_csv(self.current, case="mono")
        self.assertEqual(self.compare().returncode, 1)

    def test_invalid_measurements(self):
        for field, value in (("case", ""), ("avg_cpu_percent", "nan"), ("peak_cpu_percent", "inf"),
                             ("latency_ms", -1), ("overruns", 1.2)):
            with self.subTest(field=field):
                self.write_csv(self.current, **{field: value})
                result = self.compare()
                self.assertEqual(result.returncode, 1)
                self.assertIn(field, result.stderr)

    def test_invalid_comparison_thresholds(self):
        for flag, value in (("--p99-ratio", "nan"), ("--avg-ratio", "inf"), ("--latency-ms", "-1")):
            with self.subTest(flag=flag):
                result = self.compare(flag, value)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(flag, result.stderr)
                self.assertFalse(self.report.exists())

    @unittest.skipUnless(os.getenv("SOFTLOTUS_BENCHMARK_EXE"), "Requires the native benchmark target")
    def test_invalid_benchmark_options(self):
        for flag, value in (("--sample-rates", "48k,96k"), ("--sample-rates", "0"),
                            ("--sample-rates", "nan"), ("--sample-rates", "48000,"),
                            ("--buffer-sizes", "0"), ("--buffer-sizes", "64,,-1"),
                            ("--buffer-sizes", "256.5"), ("--buffer-sizes", "1000000"),
                            ("--cpu-avg-48", "inf"), ("--cpu-p99-96", "-1"),
                            ("--cpu-peak-48", "8%"), ("--latency-ms", "nan"),
                            ("--cpu-p99-48", None)):
            with self.subTest(flag=flag, value=value):
                command = [os.environ["SOFTLOTUS_BENCHMARK_EXE"], "--spike-check", "--output", self.report, flag]
                if value is not None:
                    command.append(value)
                result = subprocess.run(command, capture_output=True, text=True, timeout=10)
                self.assertEqual(result.returncode, 1)
                self.assertIn(flag, result.stderr)
                self.assertFalse(self.report.exists())

    @unittest.skipUnless(os.getenv("SOFTLOTUS_BENCHMARK_EXE") and Path("/dev/full").exists(),
                         "Requires the native benchmark and /dev/full")
    def test_failed_output_writes(self):
        # /dev/full opens successfully, then rejects the buffered writes.
        for option, message in (("--output", "benchmark CSV"), ("--checklist", "listening checklist"),
                                ("--behavior-report", "behavior report")):
            with self.subTest(option=option):
                args = (["--spike-check", "--sample-rates", "8000", "--buffer-sizes", "256"]
                        if option == "--output" else ["--behavior-only"])
                result = subprocess.run(
                    [os.environ["SOFTLOTUS_BENCHMARK_EXE"], *args, option, "/dev/full"],
                    cwd=self.current.parent, capture_output=True, text=True, timeout=90,
                )
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn("Failed to write " + message, result.stderr)

    def test_independent_regressions(self):
        for metric, value, message in (
            ("avg_cpu_percent", 3, "avg CPU regression"),
            ("latency_ms", 2, "latency regression"),
            ("overruns", 1, "overruns increased"),
        ):
            with self.subTest(metric=metric):
                self.write_csv(self.current, **{metric: value})
                result = self.compare()
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertIn(message, result.stdout)
                self.assertNotIn("wall P99 regression", result.stdout)


if __name__ == "__main__":
    unittest.main()
