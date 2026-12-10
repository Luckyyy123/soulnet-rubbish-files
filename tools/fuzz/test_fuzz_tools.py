"""Exercise runner budgets and corpus provenance without a game process."""
from __future__ import annotations
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import run_local_fuzz as runner
import seed_corpus as seeds

SOURCE = Path(__file__).resolve().parents[2]
WORK = SOURCE / "work/local_fuzz_tool_tests"

class FuzzToolsTests(unittest.TestCase):
    def setUp(self) -> None:
        WORK.mkdir(parents=True, exist_ok=True)
        self.directory = tempfile.TemporaryDirectory(dir=WORK)
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def test_corpus_is_deterministic_and_tracks_current_fixtures(self) -> None:
        a = seeds.create(SOURCE, self.root / "a")
        b = seeds.create(SOURCE, self.root / "b")
        self.assertEqual(a, b)
        expected = sorted((SOURCE / "tests/contract_cases").glob("*.case"))
        self.assertEqual(len(expected), len(a["caseSources"]))
        for item, case in zip(a["caseSources"], expected):
            self.assertEqual(item["sha256"], hashlib.sha256(case.read_bytes()).hexdigest())
        files_a = {str(p.relative_to(self.root / "a")): p.read_bytes() for p in (self.root / "a").rglob("*") if p.is_file()}
        files_b = {str(p.relative_to(self.root / "b")): p.read_bytes() for p in (self.root / "b").rglob("*") if p.is_file()}
        self.assertEqual(files_a, files_b)
        self.assertTrue(all(0 < len(value) <= seeds.MAX_INPUT for value in files_a.values()))
        self.assertTrue(all(value.startswith(b"BSF1") for name, value in files_a.items() if name.startswith("policy")))

    def test_capsule_rejects_unbounded_operation_counts_and_bytes(self) -> None:
        op = seeds.operation(63, b"\0")
        for operations in ([], [op] * 9):
            with self.assertRaises(ValueError):
                seeds.capsule(operations)
        with self.assertRaises(ValueError):
            seeds.capsule([seeds.operation(63, bytes(65535))])
        with self.assertRaises(ValueError):
            seeds.operation(63, bytes(65536))

    def test_runner_captures_failure_and_enforces_log_budget(self) -> None:
        result = runner.execute([sys.executable, "-c", "raise SystemExit(7)"], self.root / "fail.log", 3, os.environ.copy(), self.root)
        self.assertEqual(7, result["exitCode"])
        self.assertEqual("failed", result["status"])
        with patch.object(runner, "MAX_LOG_BYTES", 64):
            result = runner.execute([sys.executable, "-c", "print('x'*1000)"], self.root / "large.log", 3, os.environ.copy(), self.root)
        self.assertTrue(result["logBudgetExceeded"])
        self.assertEqual(64, (self.root / "large.log").stat().st_size)

    def test_runner_enforces_wall_time_and_file_budget(self) -> None:
        result = runner.execute([sys.executable, "-c", "import time; time.sleep(5)"], self.root / "timeout.log", 1, os.environ.copy(), self.root)
        self.assertTrue(result["timeout"])
        program = "import pathlib,sys,time; p=pathlib.Path(sys.argv[1]); [(p/str(i)).write_bytes(b'x') for i in range(4)]; time.sleep(5)"
        with patch.object(runner, "MAX_RUN_FILES", 3):
            result = runner.execute([sys.executable, "-c", program, str(self.root)], self.root / "files.log", 3, os.environ.copy(), self.root)
        self.assertTrue(result["fileBudgetExceeded"])
        self.assertEqual("failed", result["status"])

    def test_cli_rejects_outputs_outside_work_before_creating_files(self) -> None:
        for destination in (SOURCE / "Release", SOURCE / "tests/fuzz/should_not_exist"):
            result = subprocess.run([sys.executable, str(Path(runner.__file__)), "--output-root", str(destination)],
                                    stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                    timeout=5, shell=False)
            self.assertEqual(2, result.returncode)
            self.assertIn(b"work directory", result.stderr)

    def test_zero_exit_requires_mode_specific_runtime_evidence(self) -> None:
        log = self.root / "evidence.log"
        log.write_text("", encoding="utf-8")
        result = {"status": "passed", "exitCode": 0, "instrumentedCounters": None}
        runner.require_runtime_evidence(result, "fuzz", log, self.root)
        self.assertEqual("failed", result["status"])
        valid = {"status": "passed", "instrumentedCounters": 10, "completedRuns": 20, "features": 5, "coveredEdges": None}
        runner.require_runtime_evidence(valid, "fuzz", log, self.root)
        self.assertTrue(valid["runtimeEvidenceVerified"])
        log.write_text("Executed owned-input in 2 ms\n", encoding="utf-8")
        replay = {"status": "passed", "instrumentedCounters": 10}
        runner.require_runtime_evidence(replay, "replay", log, self.root)
        self.assertTrue(replay["runtimeEvidenceVerified"])
        minimized = {"status": "passed", "instrumentedCounters": 10}
        runner.require_runtime_evidence(minimized, "minimize", log, self.root)
        self.assertEqual("failed", minimized["status"])
        (self.root / "minimized.bin").write_bytes(b"owned")
        minimized["status"] = "passed"
        runner.require_runtime_evidence(minimized, "minimize", log, self.root)
        self.assertTrue(minimized["minimizationCandidateProduced"])
        self.assertFalse(minimized["minimizedCrashReproduced"])

if __name__ == "__main__":
    unittest.main()
