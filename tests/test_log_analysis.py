"""Owned-file unit tests; optional real replay integration, no game or DLL load."""
from __future__ import annotations
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
WORKSPACE = ROOT / "work" / "log_analysis_tests"
CONTRACT_REPLAY = os.environ.get("BS_ANALYSIS_CONTRACT_REPLAY")
STREAM_REPLAY = os.environ.get("BS_ANALYSIS_STREAM_REPLAY")
spec = importlib.util.spec_from_file_location("rf_log_analysis", ROOT / "tools" / "analyze_test_logs.py")
module = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = module
spec.loader.exec_module(module)


def line(body: str, timestamp: str = "2026-10-29 12:30:00.000") -> str:
    return f"[{timestamp}] [Event] [info] [Log] {body}\n"


def report(kind: str, status: str = "complete") -> dict:
    result = {"scope": module.SCOPES[kind], "status": status, "first_issue": "none",
              "events": 1, "reports": 1, "runs": 1, "incomplete_signals": 0,
              "diagnostic_violations": 0, "syntax_errors": 0, "missing_events": 0}
    if kind == "contract":
        result.update(decisions=[1, 0, 0, 0, 0], reasons=[0, 1] + [0] * 17)
    return result


def combined_log(build: str = "contract-r1-owned", dll_hash: str = "a" * 64) -> str:
    bodies = [module.HEADER, "构建标识：" + build,
              f"【DLL文件指纹】SHA256={dll_hash}（当前磁盘DLL文件，用于对照版本，不是原生会话权限）。",
              "【防护累计】检查=17；拒绝=1；修改=0。",
              "BS_STREAM_V1 S", "BS_STREAM_V1 R 2 2 0 0 2 0 256 3 0 0",
              "BS_STREAM_V1 E 1 1 100 3 1 1 4 0 7 0 0 0",
              "BS_STREAM_V1 E 2 1 101 3 2 1 4 0 7 8 1 0",
              "BS_CONTRACT_V1 S", "BS_CONTRACT_V1 R 1 1 0 0 1 0 256 2",
              "BS_CONTRACT_V1 E 1 100 63 1 0 1 15 15 0 1 0 0 1 0"]
    return "".join(line(body) for body in bodies)


class Base(unittest.TestCase):
    def setUp(self) -> None:
        WORKSPACE.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(prefix="owned_", dir=WORKSPACE)
        self.folder = Path(self.temporary.name)
        self.tools = self.folder / "tools"
        self.tools.mkdir()
        for name in ("contract.exe", "stream.exe"):
            (self.tools / name).write_bytes(b"owned test placeholder; not executed")

    def tearDown(self) -> None:
        # Verify the exact resolved recursive-cleanup target before removal.
        target, workspace = self.folder.resolve(), WORKSPACE.resolve()
        self.assertEqual(os.path.commonpath((str(target), str(workspace))), str(workspace))
        self.assertNotEqual(target, workspace)
        self.temporary.cleanup()

    def source(self, name: str = "日志.txt", text: str = "") -> Path:
        path = self.folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def analyze(self, inputs, output: str = "report", limits=module.Limits()):
        def replay(kind, executable, source, destination, budgets):
            value = report(kind)
            (destination / (kind + ".json")).write_text(json.dumps(value), encoding="utf-8")
            return {"execution_status": "ok", "exit_code": 0, "report": value}
        with mock.patch.object(module, "run_replay", side_effect=replay):
            return module.analyze(inputs, self.folder / output, self.tools / "contract.exe",
                                  self.tools / "stream.exe", limits)


class DiscoveryTests(Base):
    def test_duplicate_paths_and_same_names_in_two_folders(self):
        first = self.source("甲/rfLog_2026-10-29.txt", combined_log())
        second = self.source("乙/rfLog_2026-10-29.txt", combined_log("other", "b" * 64))
        before = {p: p.read_bytes() for p in (first, second)}
        result = self.analyze([first, first, second])
        self.assertEqual(len(result["files"]), 2)
        self.assertTrue(result["mixed_builds"])
        self.assertTrue(any(x.startswith("duplicate_input_ignored:") for x in result["warnings"]))
        archived = [self.folder / "report" / x["archive_relative"] for x in result["files"]]
        self.assertNotEqual(archived[0].name, archived[1].name)
        for path, original in before.items():
            self.assertEqual(path.read_bytes(), original)
        for entry, source in zip(result["files"], (first, second)):
            self.assertEqual(entry["sha256"], hashlib.sha256(source.read_bytes()).hexdigest())
        self.assertTrue((self.folder / "report" / "汇总.md").is_file())

    def test_top_level_only_and_no_logs(self):
        inputs = self.folder / "inputs"
        inputs.mkdir()
        self.source("inputs/nested/hidden.txt", "ignored")
        self.source("inputs/ignored.bin", "ignored")
        with self.assertRaises(module.AnalysisError):
            self.analyze([inputs])
        self.source("inputs/改名.TXT", combined_log())
        result = self.analyze([inputs])
        self.assertEqual(len(result["files"]), 1)
        self.assertEqual(result["files"][0]["source_name"], "改名.TXT")

    def test_file_batch_and_count_budgets(self):
        first, second = self.source("1.txt", "1234"), self.source("2.txt", "5678")
        for limits in (module.Limits(max_file_bytes=3), module.Limits(max_total_bytes=7), module.Limits(max_files=1)):
            with self.assertRaises(module.AnalysisError):
                self.analyze([first, second], limits=limits)
        self.assertFalse((self.folder / "report").exists())
        for limits in (module.Limits(max_files=17), module.Limits(max_file_bytes=module.MAX_FILE_BYTES + 1),
                       module.Limits(max_total_bytes=module.MAX_TOTAL_BYTES + 1), module.Limits(timeout_seconds=float("nan"))):
            with self.assertRaises(module.AnalysisError):
                limits.validate()

    def test_scan_budget(self):
        inputs = self.folder / "inputs"
        inputs.mkdir()
        for number in range(module.MAX_DIRECTORY_ENTRIES + 1):
            (inputs / f"{number}.bin").touch()
        with self.assertRaises(module.AnalysisError):
            module.discover([inputs], module.Limits())

    def test_output_overlap_existing_and_missing_parent(self):
        inputs = self.folder / "inputs"
        inputs.mkdir()
        source = self.source("inputs/test.txt", combined_log())
        with self.assertRaises(module.AnalysisError):
            self.analyze([inputs], "inputs/new")
        with self.assertRaises(module.AnalysisError):
            self.analyze([source], "inputs")
        with self.assertRaises(module.AnalysisError):
            self.analyze([source], "missing/new")

    def test_symlink_file_and_directory_rejected(self):
        target = self.source("target.txt", "owned")
        link = self.folder / "linked.txt"
        try:
            link.symlink_to(target)
        except (OSError, NotImplementedError):
            self.skipTest("symlink creation is unavailable on this host")
        with self.assertRaises(module.AnalysisError):
            module.discover([link], module.Limits())
        directory = self.folder / "linked_directory"
        directory.symlink_to(self.tools, target_is_directory=True)
        with self.assertRaises(module.AnalysisError):
            module.regular_path(directory, directory=True)

    @unittest.skipUnless(os.name == "nt", "Windows junction test")
    def test_junction_parent_rejected(self):
        target = self.folder / "junction_target"
        target.mkdir()
        (target / "owned.txt").write_text("owned", encoding="utf-8")
        link = self.folder / "junction"
        process = subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", str(link), str(target)], capture_output=True)
        if process.returncode:
            self.skipTest("junction creation is unavailable")
        with self.assertRaises(module.AnalysisError):
            module.discover([link / "owned.txt"], module.Limits())


class MetadataTests(Base):
    def test_official_metadata_and_no_false_name_markers(self):
        fake = (line("Player 1 (BS_CONTRACT_V1 S) has connected") +
                line("Player 2 (构建标识：evil) has connected") +
                "构建标识：bare-fake\n" + line("Player 1 (BS_LOG_LIMIT_V1 capacity) has connected"))
        source = self.source(text=fake + combined_log())
        data = module.metadata(source)
        self.assertEqual(data["build_ids"], ["contract-r1-owned"])
        self.assertEqual(data["dll_sha256"], ["a" * 64])
        self.assertEqual(data["test_header_count"], 1)
        self.assertEqual(data["contract_start_markers"], 1)
        self.assertFalse(data["capacity_marker_seen"])

    def test_repeated_headers_latest_not_sum(self):
        source = self.source(text=combined_log() + line("【防护累计】检查=20；拒绝=2。") + combined_log("second", "b" * 64))
        data = module.metadata(source)
        self.assertEqual(data["test_header_count"], 2)
        self.assertEqual(data["header_segments"][0]["latest_summaries"]["防护累计"]["text"], "【防护累计】检查=20；拒绝=2。")
        self.assertEqual(data["latest_summaries"]["防护累计"]["text"], "【防护累计】检查=17；拒绝=1；修改=0。")
        self.assertEqual(data["build_ids"], ["contract-r1-owned", "second"])

    def test_metadata_limits_and_invalid_utf8(self):
        source = self.source(text="".join(line(module.HEADER) for _ in range(module.MAX_HEADERS + 2)))
        with source.open("ab") as file:
            file.write(b"x" * 2000 + b"\n\xff\n")
        data = module.metadata(source)
        self.assertEqual(len(data["header_segments"]), module.MAX_HEADERS)
        self.assertTrue(data["metadata_retention_exhausted"])
        self.assertEqual(data["oversized_metadata_lines"], 1)
        self.assertEqual(data["invalid_utf8_lines"], 1)

    def test_capacity_exact_token(self):
        for message in ("BS_LOG_LIMIT_V1", "BS_LOG_LIMIT_V1 中文说明", "BS_LOG_LIMIT_V1\t说明"):
            self.assertTrue(module.metadata(self.source(text=line(message)))["capacity_marker_seen"])
        for message in ("BS_LOG_LIMIT_V12", "BS_LOG_LIMIT_V1_suffix", "Player (BS_LOG_LIMIT_V1)"):
            self.assertFalse(module.metadata(self.source(text=line(message)))["capacity_marker_seen"])

    def test_empty_missing_metadata_and_escaped_report(self):
        source = self.source("[evil](https-example)_a.txt", "")
        result = self.analyze([source])
        self.assertIn("缺构建标识", result["files"][0]["notes"])
        self.assertIn("缺自动测试单头", result["files"][0]["notes"])
        rendered = (self.folder / "report" / "汇总.md").read_text(encoding="utf-8")
        self.assertNotIn("[evil](", rendered)
        self.assertIn("\\[evil\\]", rendered)
        self.assertNotIn("<script>", module.display("<script>"))


class ProcessTests(Base):
    def stub(self, text: str) -> Path:
        path = self.folder / "stub.py"
        path.write_text(text, encoding="utf-8")
        return path

    def test_bounded_process_normal_timeout_and_output(self):
        source = self.stub("import os\nos.write(1,b'hello')\nos.write(2,b'notice')\n")
        result = module.run_bounded_process([sys.executable, str(source)], 2)
        self.assertEqual(result["status"], "exited")
        self.assertEqual(result["stdout"], b"hello")
        self.assertEqual(result["stderr"], b"notice")
        source = self.stub("import time\ntime.sleep(5)\n")
        result = module.run_bounded_process([sys.executable, str(source)], 0.1)
        self.assertEqual(result["status"], "timeout")
        source = self.stub("import os\nos.write(1,b'x'*1000000)\n")
        result = module.run_bounded_process([sys.executable, str(source)], 2)
        self.assertEqual(result["status"], "output_budget")
        self.assertLessEqual(len(result["stdout"]), module.MAX_TOOL_OUTPUT)

    def replay_with(self, raw: bytes, code: int = 0):
        destination = self.folder / "diagnostics"
        destination.mkdir(exist_ok=True)
        def execute(command, timeout):
            Path(command[-1]).write_bytes(raw)
            return {"status": "exited", "exit_code": code, "stdout": b"", "stderr": b""}
        with mock.patch.object(module, "run_bounded_process", side_effect=execute):
            return module.run_replay("contract", self.tools / "contract.exe", self.source(text="owned"), destination, module.Limits())

    def test_replay_report_schema_and_exit_agreement(self):
        data = report("contract")
        self.assertEqual(self.replay_with(json.dumps(data).encode())["execution_status"], "ok")
        data["status"] = "diagnostic_violation"
        self.assertEqual(self.replay_with(json.dumps(data).encode(), 1)["execution_status"], "ok")
        self.assertEqual(self.replay_with(json.dumps(data).encode(), 0)["execution_status"], "invalid_report")
        for raw in (b"not json", b'{"status":"complete","status":"incomplete"}', b'{"x":NaN}', b"x" * (module.MAX_REPORT_BYTES + 1)):
            self.assertEqual(self.replay_with(raw)["execution_status"], "invalid_report")
        data = report("contract")
        data["events"] = True
        self.assertEqual(self.replay_with(json.dumps(data).encode())["execution_status"], "invalid_report")

    def test_tool_failure_still_keeps_snapshot_and_summary(self):
        source = self.source(text=combined_log())
        with mock.patch.object(module, "run_replay", return_value={"execution_status": "timeout", "report": None}):
            result = module.analyze([source], self.folder / "report", self.tools / "contract.exe", self.tools / "stream.exe")
        self.assertEqual(result["analysis_status"], "completed_with_tool_errors")
        self.assertEqual(source.read_text(encoding="utf-8"), combined_log())
        self.assertTrue((self.folder / "report" / "summary.json").is_file())

    def test_missing_replay_json_is_a_per_file_tool_error(self):
        destination = self.folder / "diagnostics"
        destination.mkdir()
        execution = {"status": "exited", "exit_code": 2, "stdout": b"", "stderr": b"owned error"}
        with mock.patch.object(module, "run_bounded_process", return_value=execution):
            result = module.run_replay("contract", self.tools / "contract.exe", self.source(), destination, module.Limits())
        self.assertEqual(result["execution_status"], "invalid_report")
        self.assertIsNone(result["report"])
        self.assertEqual((destination / "contract.stderr.txt").read_bytes(), b"owned error")


class SamplingMetadataTests(Base):
    def record(self, mask=7, values=None):
        numbers = values or [0] * 24
        return "BS_DIAGNOSTIC_SAMPLING_V1 R " + " ".join(map(str, [mask, *numbers]))

    def test_sampled_is_not_full_capture_or_loss(self):
        values = [1000000, 999999, 1, 0, 0, 0, 0, 0] * 3
        source = self.source(text=combined_log() + line(self.record(values=values)))
        result = self.analyze([source])
        item = result["files"][0]
        self.assertTrue(item["metadata"]["sampling_enabled"])
        self.assertFalse(item["metadata"]["sampling_observation_loss"])
        self.assertEqual(item["metadata"]["latest_sampling"]["receive"]["omitted"], 999999)
        self.assertEqual(item["metadata"]["latest_sampling"]["stream"]["unit"], "calls")
        self.assertEqual(item["replay"]["contract"]["report"]["status"], "complete")
        self.assertTrue(any("采样" in note for note in item["notes"]))
        self.assertIn("complete (sampled)", (self.folder / "report/汇总.md").read_text(encoding="utf-8"))

    def test_sampler_contention_is_observation_loss(self):
        values = [10, 8, 1, 0, 0, 1, 0, 0] + [0] * 16
        result = module.metadata(self.source(text=line(self.record(values=values))))
        self.assertTrue(result["sampling_observation_loss"])
        self.assertEqual(result["sampling_records"], 1)

    def test_bad_sampling_record_never_silently_accepted(self):
        valid = self.record()
        cases = [valid + " 0", valid.replace(" R ", " E "), self.record(mask=8),
                 self.record(values=[0] * 23 + [1]), valid.replace(" R 7", " R -1"),
                 self.record(values=[1 << 64] + [0] * 23)]
        result = module.metadata(self.source(text="".join(line(value) for value in cases)))
        self.assertEqual(result["invalid_sampling_records"], len(cases))
        self.assertFalse(result["sampling_enabled"])

    def test_file_losses_separate_from_routine_budget(self):
        def receive(critical=0, failed=0):
            return "BS_RECEIVE_DIAGNOSTIC_LOSS_V1 full=0 busy=0 pending=0 file_critical_lost=" + str(critical) + " file_routine_omitted=999999 file_write_failed=" + str(failed) + " file_critical_pending=0 | 不是游戏丢包"
        meta = module.metadata(self.source(text=line(receive())))
        self.assertFalse(meta["file_observation_loss"])
        meta = module.metadata(self.source(text=line(receive(critical=1))))
        self.assertTrue(meta["file_observation_loss"])
        meta = module.metadata(self.source(text=line(receive(failed=1))))
        self.assertTrue(meta["file_observation_loss"])

    def test_saturated_counter_is_not_an_actual_count(self):
        values = [(1 << 64) - 1] + [0] * 23
        item = self.analyze([self.source(text=combined_log() + line(self.record(values=values)))])["files"][0]
        self.assertTrue(item["metadata"]["diagnostic_counters_saturated"])
        self.assertTrue(any("饱和" in note for note in item["notes"]))


class RealReplayTests(Base):
    def test_real_replayers_on_owned_combined_log(self):
        if not CONTRACT_REPLAY or not STREAM_REPLAY:
            self.skipTest("provide real replay executables for integration")
        source = self.source(text=combined_log())
        result = module.analyze([source], self.folder / "report", CONTRACT_REPLAY, STREAM_REPLAY)
        self.assertEqual(result["analysis_status"], "completed")
        for replay in result["files"][0]["replay"].values():
            self.assertEqual(replay["report"]["status"], "complete")
        self.assertEqual(result["files"][0]["replay"]["contract"]["report"]["decisions"][0], 1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--workspace")
    parser.add_argument("--contract-replay")
    parser.add_argument("--stream-replay")
    options, remaining = parser.parse_known_args()
    if options.workspace:
        WORKSPACE = Path(options.workspace).absolute()
    CONTRACT_REPLAY = options.contract_replay or CONTRACT_REPLAY
    STREAM_REPLAY = options.stream_replay or STREAM_REPLAY
    unittest.main(argv=[sys.argv[0], *remaining])
