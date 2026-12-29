"""Regression tests for the Python coverage driver. No real subprocess or runtime needed."""

import importlib.util
import io
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock


spec = importlib.util.spec_from_file_location("driver", Path(__file__).resolve().parents[1] / "coverage_py.py")
driver = importlib.util.module_from_spec(spec)
spec.loader.exec_module(driver)


class CoverageDriverTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        # A parent named 'tests' must not exclude the whole inventory.
        self.repo = Path(tmp.name).resolve() / "tests" / "repo"
        for path in driver.FOLDERS:
            (self.repo / path).mkdir(parents=True)
        self.seen = self.repo / driver.FOLDERS[0] / "known.py"
        self.unseen = self.repo / driver.FOLDERS[-1] / "unseen.py"
        self.seen.write_text("a = 1\nb = 2\n", encoding="utf-8")
        self.unseen.write_text("c = 3\n", encoding="utf-8")
        self.cov = mock.Mock()
        self.cov.get_data.return_value.measured_files.return_value = [str(self.seen)]
        self.cov.analysis2.side_effect = lambda path: (
            (path, [1, 2], [], [], "") if path == str(self.seen)
            else (path, [1], [], [1], "1")
        )

    def test_denominator_includes_unseen_files(self):
        vendor = self.seen.parent / "lib"
        vendor.mkdir()
        (vendor / "external.py").touch()
        text = driver.report(self.cov, self.repo)
        self.assertIn("FILES: 1 imported, 1 never imported, 2 total", text)
        self.assertIn("unseen.py", text)
        self.assertIn("IMPORTED: 2/2 = 100.0%", text)
        self.assertIn("2/3 = 66.7%", text)

    def test_unseen_analysis_error_is_fatal(self):
        def analyze(path):
            if path == str(self.unseen):
                raise ValueError("syntax")
            return path, [1, 2], [], [], ""
        self.cov.analysis2.side_effect = analyze
        with self.assertRaisesRegex(ValueError, "unseen.py"):
            driver.report(self.cov, self.repo)

    def test_missing_source_root_cannot_shrink_total(self):
        (self.repo / driver.FOLDERS[1]).rmdir()
        with self.assertRaises(OSError):
            driver.inventory(self.repo)

    def test_rounding_does_not_claim_complete_coverage(self):
        self.assertEqual(driver.percentage(49999, 50000), "<100%")
        self.assertEqual(driver.percentage(50000, 50000), "100.0%")

    def test_foreign_staged_copy_cannot_count_twice(self):
        self.cov.get_data.return_value.measured_files.return_value.append("other/known.py")
        with self.assertRaisesRegex(ValueError, "Unmapped coverage file"):
            driver.report(self.cov, self.repo)

    def _invoke(self, effects):
        out = self.repo / "results"
        out.mkdir()
        (out / ".coveragerc").write_text("keep", encoding="utf-8")
        (out / "report.txt").write_text("old 100%", encoding="utf-8")
        with mock.patch.object(driver, "OUT", out), \
                mock.patch.object(driver.sys, "argv", ["coverage_py.py", "dds"]), \
                mock.patch.object(driver.sys, "stderr", io.StringIO()), \
                mock.patch.object(driver.subprocess, "run", side_effect=effects):
            self.assertEqual(driver.main(), 1)
        self.assertEqual((out / ".coveragerc").read_text(encoding="utf-8"), "keep")
        body = (out / "report.txt").read_text(encoding="utf-8")
        self.assertNotIn("100%", body)
        return body

    def test_failed_suite_cannot_publish_totals(self):
        text = self._invoke([subprocess.CompletedProcess([], 3, "", "test failed")])
        self.assertIn("dds/run_tests.py exited 3", text)
        self.assertIn("test failed", text)

    def test_failed_combine_is_fatal(self):
        text = self._invoke([
            subprocess.CompletedProcess([], 0, "", ""),
            subprocess.CalledProcessError(2, ["coverage", "combine"]),
        ])
        self.assertIn("combine", text)


if __name__ == "__main__":
    unittest.main()
