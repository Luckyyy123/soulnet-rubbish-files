"""Only mock memory; never opens a game process."""
import copy
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
try:
    SPEC = importlib.util.spec_from_file_location("state_collector_tested", ROOT / "tools/collect_game_state.py")
    observer = importlib.util.module_from_spec(SPEC)
    SPEC.loader.exec_module(observer)
finally:
    sys.path.remove(str(ROOT / "tools"))


class Memory:
    def __init__(self, prepared, layout):
        self.prepared, self.layout = prepared, layout
        self.base = 0x140000000
        self.cells, self.reads = {}, []
        self.opened = None
        self.closed = False
        self.state_calls = self.module_calls = 0
        self.change_start = self.change_module = False
        for rva in layout["roots"].values():
            self.put(self.base + rva, 0)

    def put(self, address, value, width=8):
        self.cells[address] = value.to_bytes(width, "little")

    def read(self, address, width):
        self.reads.append((address, width))
        data = self.cells.get(address, b"")
        return {"complete": len(data) == width, "data": data, "error": None if len(data) == width else "mock_read_failure"}

    def open(self, pid, rights):
        self.opened = (pid, rights)

    def close(self):
        self.closed = True

    def query_image(self):
        return str(self.prepared["image_path"])

    def process_state(self):
        self.state_calls += 1
        return {"start_filetime": 123456 + int(self.change_start and self.state_calls > 1), "exit_filetime": 0, "exit_code": 259}

    def main_module(self, pid, image):
        self.module_calls += 1
        return {"base": self.base + int(self.change_module and self.module_calls > 1), "size": self.layout["image_size"], "path": str(image)}


class StateCollectorTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name)
        self.image = root / "DarkSoulsIII.exe"
        self.image.write_bytes(b"mock disk data, never executable")
        self.raw = json.loads((ROOT / "native_state_layout.json").read_text())
        self.prepared = {"manifest": {k: self.raw[k] for k in ("timestamp", "image_size")},
                         "image_sha256": self.raw["game_sha256"], "image_path": self.image.resolve()}
        self.layout_path = root / "layout.json"
        self.layout_path.write_text(json.dumps(self.raw))
        self.layout, self.digest = observer.load_layout(self.layout_path, self.prepared)
        self.api = Memory(self.prepared, self.layout)

    def sample(self):
        return observer.sample(self.api, self.api.base, self.layout)

    def observe(self, delay=lambda _: None, **kwargs):
        return observer.observe(self.prepared, self.layout, 42, 123456, self.api, delay, **kwargs)

    def session(self, count=1):
        o = self.layout["offsets"]
        manager, session, begin = 0x10000, 0x20000, 0x30000
        self.api.put(self.api.base + self.layout["roots"]["session_manager"], manager)
        self.api.put(manager + o["manager_session"], session)
        self.api.put(session + o["session_lobby"], 55)
        self.api.put(session + o["session_begin"], begin)
        self.api.put(session + o["session_end"], begin + count * 8)
        for i in range(min(count, 16)):
            member, backing, identity = 0x40000 + i * 0x1000, 0x80000 + i * 0x1000, 0xc0000 + i * 0x1000
            self.api.put(begin + i * 8, member)
            self.api.put(member + o["member_owner"], int(i == 0), 1)
            self.api.put(member + o["member_sid"], 100 + i)
            self.api.put(member + o["member_wrapper"] + o["wrapper_backing"], backing)
            self.api.put(backing + o["backing_identity"], identity)
            self.api.put(identity + o["identity_sid"], 100 + i)
        return session, begin

    def test_null_roots_are_observations_not_failed_reads(self):
        result = self.observe()
        self.assertEqual(result["status"], "stable_diagnostics")
        self.assertTrue(result["identity_validated"])
        self.assertEqual(len(self.api.reads), 8)
        self.assertIsNone(result["samples"][0]["state"]["local"]["sid"])
        self.assertEqual(self.api.opened, (42, 0x1010))
        self.assertTrue(self.api.closed)

    def test_read_failure_is_not_zero(self):
        del self.api.cells[self.api.base + self.layout["roots"]["world"]]
        result = self.observe()
        self.assertEqual(result["status"], "partial_or_changed")
        self.assertIsNone(result["samples"][0]["state"]["roots"]["world"])
        self.assertEqual(result["samples"][0]["reads"][0]["status"], "read_failed")

    def test_member_arrays_are_bounded_and_values_preserved(self):
        self.session(16)
        result = self.sample()
        self.assertFalse(result["errors"])
        self.assertEqual(result["state"]["session"]["member_count"], 16)
        self.assertEqual(result["state"]["session"]["owners"], 1)
        self.assertEqual(result["state"]["members"][-1]["identity_sid"], 115)
        self.assertLessEqual(result["read_requests"], 192)
        self.assertLessEqual(result["read_bytes"], 4096)

    def test_invalid_extents_never_read_array(self):
        for count in (17, 0xffff):
            with self.subTest(count=count):
                self.api = Memory(self.prepared, self.layout)
                _, begin = self.session(count)
                result = self.sample()
                self.assertTrue(result["errors"])
                self.assertFalse(any(address == begin for address, _ in self.api.reads))

    def test_unknown_owner_count_is_distinct_from_zero(self):
        self.session()
        owner_address = 0x40000 + self.layout["offsets"]["member_owner"]
        self.api.put(owner_address, 0, 1)
        known = self.sample()
        self.assertFalse(known["errors"])
        self.assertEqual(known["state"]["session"]["owners"], 0)
        del self.api.cells[owner_address]
        unknown = self.sample()
        self.assertIsNone(unknown["state"]["members"][0]["owner_flag"])
        self.assertIsNone(unknown["state"]["session"]["owners"])
        self.assertTrue(any(row["field"] == "member[0].owner" and row["status"] == "read_failed"
                            for row in unknown["errors"]))

    def test_reversed_and_unaligned_extents(self):
        session, begin = self.session()
        for end in (begin - 8, begin + 1):
            with self.subTest(end=end):
                self.api.put(session + self.layout["offsets"]["session_end"], end)
                self.assertTrue(self.sample()["errors"])

    def test_empty_session_vector_is_distinct(self):
        session, _ = self.session(0)
        self.api.put(session + self.layout["offsets"]["session_begin"], 0)
        self.api.put(session + self.layout["offsets"]["session_end"], 0)
        result = self.sample()
        self.assertFalse(result["errors"])
        self.assertEqual(result["state"]["session"]["member_count"], 0)
        self.assertEqual(result["state"]["session"]["owners"], 0)

    def test_null_member_is_invalid_observation(self):
        _, begin = self.session()
        self.api.put(begin, 0)
        result = self.sample()
        self.assertTrue(any(item["status"] == "null_member" for item in result["errors"]))

    def test_zero_scalar_and_float_bits_preserved(self):
        o = self.layout["offsets"]
        self.api.put(self.api.base + self.layout["roots"]["world"], 0x10000)
        self.api.put(0x10000 + o["world_player"], 0x20000)
        self.api.put(0x20000 + o["player_sid"], 0, 2)
        self.api.put(0x20000 + o["player_area"], 0, 4)
        self.api.put(0x20000 + o["player_modules"], 0x30000)
        self.api.put(0x30000 + o["modules_transform"], 0x40000)
        bits = 0x80000000 | (0x7fc01234 << 32) | (0x3f800000 << 64)
        self.api.put(0x40000 + o["transform_position"], bits, 12)
        result = self.sample()
        self.assertFalse(result["errors"])
        self.assertEqual(result["state"]["local"]["sid"], 0)
        self.assertEqual(result["state"]["local"]["position_bits"], ["0x80000000", "0x7fc01234", "0x3f800000"])
        json.dumps(result, allow_nan=False)

    def test_partial_success_flag_is_not_a_complete_value(self):
        with mock.patch.object(self.api, "read", return_value={"complete": True, "data": b"\0"}):
            result = self.sample()
        self.assertEqual(len(result["errors"]), 4)

    def test_budget_and_address_wrap_never_reach_api(self):
        reader = observer.Reader(self.api, {"reads_per_sample": 1, "bytes_per_sample": 8})
        reader.value("bad", (1 << 64) - 1, 8)
        reader.value("budget", 0x10000, 8)
        self.assertFalse(self.api.reads)
        self.assertEqual([x["status"] for x in reader.records], ["invalid_address", "budget_exceeded"])

    def test_changed_read_is_not_stable(self):
        session, _ = self.session()
        result = self.observe(delay=lambda _: self.api.put(session + self.layout["offsets"]["session_lobby"], 99))
        self.assertEqual(result["status"], "partial_or_changed")
        self.assertFalse(result["stable_observation"])

    def test_process_restart_discards_identity_claim(self):
        self.api.change_start = True
        result = self.observe()
        self.assertFalse(result["identity_validated"])
        self.assertEqual(result["status"], "runtime_error")
        self.assertTrue(self.api.closed)

    def test_module_change_or_preflight_difference_refused(self):
        self.api.change_module = True
        self.assertEqual(self.observe()["status"], "runtime_error")
        self.api = Memory(self.prepared, self.layout)
        result = self.observe(expected_game={"base": self.api.base + 1, "size": self.layout["image_size"]})
        self.assertEqual(result["status"], "runtime_error")
        self.assertFalse(self.api.reads)

    def test_close_on_read_exception(self):
        with mock.patch.object(self.api, "read", side_effect=OSError("synthetic read exception")):
            result = self.observe()
        self.assertEqual(result["status"], "runtime_error")
        self.assertTrue(self.api.closed)

    def test_layout_rejects_stale_or_unbounded_values(self):
        changes = [("game_sha256", "0" * 64), ("format", True), ("timestamp", 7), ("image_size", True)]
        for key, value in changes:
            changed = copy.deepcopy(self.raw)
            changed[key] = value
            self.layout_path.write_text(json.dumps(changed))
            with self.subTest(key=key), self.assertRaises(ValueError):
                observer.load_layout(self.layout_path, self.prepared)
        changed = copy.deepcopy(self.raw)
        changed["roots"]["world"] = "0xffffffff"
        self.layout_path.write_text(json.dumps(changed))
        with self.assertRaises(ValueError):
            observer.load_layout(self.layout_path, self.prepared)
        changed = copy.deepcopy(self.raw)
        changed["limits"]["members"] = 17
        self.layout_path.write_text(json.dumps(changed))
        with self.assertRaises(ValueError):
            observer.load_layout(self.layout_path, self.prepared)

    def arguments(self, report):
        return ["--pid", "42", "--manifest", str(self.layout_path), "--image", str(self.image),
                "--layout", str(self.layout_path), "--report", str(report)]

    def test_cli_preflight_failure_cannot_read_state_or_claim_binding(self):
        report = Path(self.temp.name) / "report.json"
        with mock.patch.object(observer.signatures, "prepare", return_value=self.prepared), \
             mock.patch.object(observer.signatures, "NativeApi"), \
             mock.patch.object(observer.signatures, "collect", return_value=({"all_signatures_match": False}, 1)), \
             mock.patch.object(observer, "observe") as observe, contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(observer.main(self.arguments(report)), 1)
            observe.assert_not_called()
        saved = json.loads(report.read_text())
        self.assertFalse(saved["binding_ready"])
        self.assertFalse(saved["lifetime_guaranteed"])
        self.assertFalse(saved["game_memory_written"])
        self.assertEqual(saved["observation"]["samples"], [])

    def test_cli_existing_report_is_preserved(self):
        report = Path(self.temp.name) / "report.json"
        report.write_text("keep this evidence")
        with mock.patch.object(observer.signatures, "NativeApi") as api, contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(observer.main(self.arguments(report)), 2)
            api.assert_not_called()
        self.assertEqual(report.read_text(), "keep this evidence")

    def test_cli_runtime_initialization_failure_has_runtime_exit(self):
        report = Path(self.temp.name) / "report.json"
        with mock.patch.object(observer.signatures, "prepare", return_value=self.prepared), \
             mock.patch.object(observer.signatures, "NativeApi", side_effect=observer.signatures.CollectionError("mock", "init failed")), \
             contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(observer.main(self.arguments(report)), 3)
        self.assertTrue(json.loads(report.read_text())["signature_preflight"]["errors"])

    def test_cli_deep_json_is_input_error_without_process_access(self):
        report = Path(self.temp.name) / "report.json"
        self.layout_path.write_text("[" * 4096 + "0" + "]" * 4096)
        with mock.patch.object(observer.signatures, "prepare", return_value=self.prepared), \
             mock.patch.object(observer.signatures, "NativeApi") as api, \
             contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(observer.main(self.arguments(report)), 2)
            api.assert_not_called()
        self.assertFalse(report.exists())


if __name__ == "__main__":
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(StateCollectorTests))
    print(json.dumps({"suite": "game_state_collector", "result": "PASS" if result.wasSuccessful() else "FAIL",
                      "tests": result.testsRun, "live_game_accessed": False, "mock_memory_only": True}))
    raise SystemExit(not result.wasSuccessful())
