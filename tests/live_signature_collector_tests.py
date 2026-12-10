"""Mocked collector contracts. Never opens or reads a live process."""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest import mock

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
try:
    SPEC = importlib.util.spec_from_file_location("collector_under_test", TOOLS / "collect_game_signatures.py")
    collector = importlib.util.module_from_spec(SPEC)
    SPEC.loader.exec_module(collector)
finally:
    sys.path.remove(str(TOOLS))


def create_fixture(root):
    image = bytearray(0x600)
    image[:2] = b"MZ"
    struct.pack_into("<I", image, 0x3C, 0x80)
    image[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", image, 0x84, 0x8664, 1, 123456, 0, 0, 0xF0, 0)
    struct.pack_into("<H", image, 0x98, 0x20B)
    struct.pack_into("<II", image, 0x98 + 56, 0x2000, 0x200)
    struct.pack_into("<I", image, 0x98 + 108, 16)
    struct.pack_into("<IIII", image, 0x188 + 8, 0x800, 0x1000, 0x400, 0x200)
    struct.pack_into("<I", image, 0x188 + 36, 0x40000040)  # Read-only DATA, never executable.
    manifest = {"timestamp": 123456, "image_size": 0x2000,
                "source_manifest_sha256": "0" * 64, "hooks": {}, "probes": [],
                "raw_call": {"rva": 0x1200, "original_hex": b"RAW TEXT".hex()}}
    for index, name in enumerate(collector.offline.PROBE_NAMES):
        payload = ("TEXT%04d" % index).encode("ascii")
        rva = 0x1000 + index * 16
        manifest["probes"].append({"name": name, "rva": rva, "expected_hex": payload.hex()})
        image[0x200 + index * 16:0x208 + index * 16] = payload
        if name in collector.offline.HOOK_NAMES:
            template = payload + b"OFFLINE METADATA FIXTURE!"
            manifest["hooks"][name] = {
                "site_rva": rva, "original_hex": payload.hex(), "probe_hex": payload.hex(),
                "trampoline_hex": template.hex(), "trampoline_sha256": hashlib.sha256(template).hexdigest(),
                "metadata": {"stolen_bytes": 8, "function_end": 8, "unwind_offset": 16,
                             "table_offset": 20, "table_count": 1,
                             "instructions": [{"offset": 0, "size": 8, "text": "ASCII data"}],
                             "installation_ready": False}}
    image[0x400:0x408] = b"RAW TEXT"
    image_path, manifest_path = root / "DarkSoulsIII.exe", root / "manifest.json"
    image_path.write_bytes(image)
    manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
    return manifest_path, image_path


class FakeApi:
    def __init__(self, prepared):
        self.prepared = prepared
        self.base = 0x140000000
        self.opened = None
        self.closed = False
        self.state_calls = 0
        self.reads = []
        self.counts = {}
        self.snapshot_failure = self.exited = self.changed_start = False
        self.unstable = self.partial = self.mismatch = None
        self.query_path = str(prepared["image_path"])
        disk = prepared["image_path"].read_bytes()
        self.header = disk[:0x200] + bytes(0xE00)
        self.allowed = {self.base + rva: (name, data) for name, (rva, data) in prepared["signatures"].items()}

    def open(self, pid, rights):
        self.opened = (pid, rights)

    def close(self):
        self.closed = True

    def query_image(self):
        return self.query_path

    def process_state(self):
        self.state_calls += 1
        final = self.state_calls > 1
        return {"start_filetime": 132000000000000000 + int(self.changed_start and final),
                "exit_filetime": 1 if self.exited and final else 0,
                "exit_code": 0 if self.exited and final else 259}

    def main_module(self, pid, path):
        if self.snapshot_failure:
            raise collector.CollectionError("module_snapshot_failed", "Mock snapshot failure")
        return {"base": self.base, "size": 0x2000, "path": str(path)}

    def read(self, address, size):
        self.reads.append((address, size))
        if address == self.base:
            assert size == 4096
            return {"data": self.header, "complete": True, "error": None}
        assert address in self.allowed, "Collector attempted an undeclared range"
        name, expected = self.allowed[address]
        assert size == len(expected), "Collector expanded a declared range"
        self.counts[address] = self.counts.get(address, 0) + 1
        if name == self.partial:
            return {"data": expected[:1], "complete": False, "error": "mock_partial_read"}
        data = expected
        if name == self.mismatch or (name == self.unstable and self.counts[address] > 1):
            data = bytes([data[0] ^ 1]) + data[1:]
        return {"data": data, "complete": True, "error": None}


class CollectorTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.manifest_path, self.image_path = create_fixture(self.root)
        self.prepared = collector.prepare(self.manifest_path, self.image_path)

    def run_fake(self, api):
        delays = []
        report, code = collector.collect(self.prepared, 1234, api, delay=delays.append)
        self.assertTrue(api.closed)
        self.assertEqual(api.opened, (1234, 0x1010))
        return report, code, delays

    def test_exact_seventeen_twice_correlation_and_forced_false_readiness(self):
        api = FakeApi(self.prepared)
        report, code, delays = self.run_fake(api)
        self.assertEqual(code, 0)
        self.assertEqual(delays, [0.025])
        self.assertEqual(len(api.reads), 35)  # One header + 17 twice.
        self.assertEqual(set(api.counts.values()), {2})
        self.assertEqual(report["coverage"], {"requested": 17, "read_twice": 17, "stable": 17, "matched": 17, "complete": True})
        self.assertEqual(report["start_filetime"], 132000000000000000)
        self.assertEqual(report["game"]["base"], api.base)
        self.assertEqual(report["game_disk_sha256"], hashlib.sha256(self.image_path.read_bytes()).hexdigest())
        self.assertEqual(report["manifest_sha256"], hashlib.sha256(self.manifest_path.read_bytes()).hexdigest())
        self.assertTrue(report["started_utc"].endswith("Z"))
        self.assertTrue(report["identity_validated"])
        for field in ("installation_ready", "live_protection_verified", "live_installation_tested",
                      "game_memory_written", "game_paused", "remote_functions_called"):
            self.assertIs(report[field], False)

    def test_stable_mismatch_and_unstable_fail_closed(self):
        for attribute, status in (("mismatch", "mismatch"), ("unstable", "unstable")):
            api = FakeApi(self.prepared)
            setattr(api, attribute, "application_consume")
            report, code, _ = self.run_fake(api)
            self.assertEqual(code, 1)
            self.assertFalse(report["all_signatures_match"])
            self.assertEqual(report["checks"][0]["status"], status)
            self.assertFalse(report["checks"][0]["match"])

    def test_partial_read_cannot_become_complete_or_match(self):
        api = FakeApi(self.prepared)
        api.partial = "application_consume"
        report, code, _ = self.run_fake(api)
        self.assertEqual(code, 1)
        self.assertEqual(report["coverage"]["read_twice"], 16)
        self.assertFalse(report["coverage"]["complete"])
        self.assertEqual(report["checks"][0]["status"], "read_failed")
        self.assertIsNone(report["checks"][0]["observed_hex"])

    def test_snapshot_failure_and_process_exit_preserve_typed_partial_report(self):
        for attribute, expected_code in (("snapshot_failure", "module_snapshot_failed"),
                                         ("exited", "process_exited"),
                                         ("changed_start", "process_identity_changed")):
            api = FakeApi(self.prepared)
            setattr(api, attribute, True)
            report, code, _ = self.run_fake(api)
            self.assertEqual(code, 3)
            self.assertEqual(report["errors"][0]["code"], expected_code)
            self.assertFalse(report["identity_validated"])
            self.assertFalse(report["all_signatures_match"])
            self.assertEqual(report["coverage"]["read_twice"], 0 if attribute == "snapshot_failure" else 17)

    def test_loaded_header_rejected_before_any_fixed_sample(self):
        api = FakeApi(self.prepared)
        header = bytearray(api.header)
        struct.pack_into("<I", header, 0x88, 999)
        api.header = bytes(header)
        report, code, delays = self.run_fake(api)
        self.assertEqual(code, 3)
        self.assertEqual(report["errors"][0]["code"], "loaded_build_identity_mismatch")
        self.assertEqual(len(api.reads), 1)
        self.assertEqual(delays, [])
        for invalid in (b"", b"MZ" + bytes(62), api.header[:100]):
            with self.assertRaises(collector.CollectionError):
                collector.loaded_identity(invalid)

    def test_other_basename_and_same_name_different_path_refused(self):
        with self.assertRaises(collector.CollectionError):
            collector.prepare(self.manifest_path, self.root / "Other.exe")
        other = self.root / "other"
        other.mkdir()
        other_image = other / "DarkSoulsIII.exe"
        other_image.write_bytes(self.image_path.read_bytes())
        api = FakeApi(self.prepared)
        api.query_path = str(other_image)
        report, code, _ = self.run_fake(api)
        self.assertEqual(code, 3)
        self.assertEqual(report["errors"][0]["code"], "process_image_mismatch")
        self.assertEqual(api.reads, [])

    def test_no_overwrite_or_input_alias_even_with_hardlink(self):
        for target in (self.manifest_path, self.image_path):
            with self.assertRaises(collector.CollectionError):
                collector.validate_report_path(target, (self.manifest_path, self.image_path))
        old = self.root / "old-archive.json"
        old.write_text("KEEP", encoding="utf-8")
        with self.assertRaises(collector.CollectionError):
            collector.validate_report_path(old, (self.manifest_path, self.image_path))
        alias = self.root / "alias.json"
        try:
            os.link(self.manifest_path, alias)
        except OSError:
            return  # Direct alias and existing evidence protections were still tested.
        with self.assertRaises(collector.CollectionError):
            collector.validate_report_path(alias, (self.manifest_path, self.image_path))
        self.assertEqual(old.read_text(encoding="utf-8"), "KEEP")

    def test_mocked_cli_creates_only_new_report_and_never_mutates_inputs(self):
        report_path = self.root / "new-report.json"
        before = {path: path.read_bytes() for path in self.root.iterdir()}
        api = FakeApi(self.prepared)
        options = ["--pid", "1234", "--manifest", str(self.manifest_path), "--image", str(self.image_path),
                   "--report", str(report_path)]
        with mock.patch.object(collector, "NativeApi", return_value=api), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(collector.main(options), 0)
        saved = json.loads(report_path.read_text(encoding="utf-8"))
        self.assertEqual(len(saved["checks"]), 17)
        self.assertEqual(before, {path: path.read_bytes() for path in before})
        with mock.patch.object(collector, "NativeApi", side_effect=AssertionError("must not reopen")), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(collector.main(options), 2)


if __name__ == "__main__":
    unittest.main(verbosity=2)
