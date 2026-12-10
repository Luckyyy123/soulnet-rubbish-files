"""Pure decoding and mocked bounded attribution; never opens live processes."""
import contextlib
import copy
import importlib.util
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest import mock

TESTS = Path(__file__).resolve().parent
TOOLS = TESTS.parent / "tools"


def load_module(name, path):
    specification = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(module)
    return module


sys.path.insert(0, str(TOOLS))
try:
    origins = load_module("origins_under_test", TOOLS / "inspect_hook_origins.py")
    support = load_module("collector_fixture_support", TESTS / "live_signature_collector_tests.py")
finally:
    sys.path.remove(str(TOOLS))


def jump(source, target, offset=0):
    return bytes(offset) + b"\xe9" + struct.pack("<i", target - source - offset - 5)


class FakeOrigins(support.FakeApi):
    def __init__(self, prepared):
        super().__init__(prepared)
        self.target_a, self.target_b = self.base + 0x100000, self.base + 0x110000
        self.blocks = {address: b"ASCII TARGET FIXTURE".ljust(256, b" ")
                       for address in (self.target_a, self.target_b)}
        self.region_queries = []
        self.region_overrides = {}
        self.target_reads = []
        self.seed_counts = {}
        self.target_counts = {}
        self.unstable_target = None
        self.unstable_seed = None
        self.failed_target = None
        self.seeds = {}
        for name, offset in origins.SEEDS.items():
            address = self.base + prepared["signatures"][name][0]
            target = self.target_a if offset == 0 else self.target_b
            self.seeds[address] = jump(address, target, offset).ljust(64, b" ")
        self.module_list = [{"name": "DarkSoulsIII.exe", "path": str(prepared["image_path"]),
                             "base": self.base, "size": 0x2000}]

    def open_origin(self, pid):
        self.opened = (pid, origins.QUERY_READ_RIGHTS)

    def modules(self, pid):
        return self.module_list

    def region(self, address):
        self.region_queries.append(address)
        assert address in self.blocks, "Unexpected region query outside declared branch targets"
        region = {"base": address, "size": 0x1000, "state": 0x1000,
                  "protect": 0x40, "allocation_base": address, "allocation_protect": 0x40,
                  "type": 0x20000, "type_name": "MEM_PRIVATE"}
        region.update(self.region_overrides.get(address, {}))
        return region

    def read(self, address, size):
        if address == self.base:
            return super().read(address, size)
        if address in self.seeds:
            assert size == 64
            self.seed_counts[address] = self.seed_counts.get(address, 0) + 1
            data = self.seeds[address]
            if address == self.unstable_seed and self.seed_counts[address] > 1:
                data = data[:-1] + bytes([data[-1] ^ 1])
            return {"complete": True, "data": data, "error": None}
        assert address in self.blocks, "Unexpected read: no scanning or arbitrary pointer dereference allowed"
        assert 0 < size <= 256
        self.target_reads.append((address, size))
        self.target_counts[address] = self.target_counts.get(address, 0) + 1
        if address == self.failed_target:
            return {"complete": False, "data": b"", "error": "mock_read_failure"}
        data = self.blocks[address][:size]
        if address == self.unstable_target and self.target_counts[address] > 1:
            data = data[:-1] + bytes([data[-1] ^ 1])
        return {"complete": True, "data": data, "error": None}


class BranchTests(unittest.TestCase):
    def test_e9_complete_truncated_negative_and_explicit_offset_only(self):
        source, target = 0x10000, 0xFF00
        branch = origins.direct_branch(jump(source, target), source)
        self.assertEqual(branch["target"], target)
        self.assertEqual(branch["kind"], "E9_rel32")
        self.assertIsNone(origins.direct_branch(jump(source, target)[:4], source))
        self.assertIsNone(origins.direct_branch(b"ASCII" + jump(source + 5, target), source))
        branch = origins.direct_branch(jump(source, target, 3), source, 3)
        self.assertEqual(branch["instruction_address"], source + 3)
        self.assertEqual(branch["target"], target)
        self.assertIsNone(origins.direct_branch(b"\xe9\xfb\xff\xff\xff", 0))

    def test_ff25_only_reads_pointer_inside_current_sample(self):
        data = b"\xff\x25" + struct.pack("<i", 2) + b"XX" + struct.pack("<Q", 0xABCDE)
        self.assertEqual(origins.direct_branch(data, 0x1000)["target"], 0xABCDE)
        self.assertIsNone(origins.direct_branch(data[:15], 0x1000))
        self.assertIsNone(origins.direct_branch(b"\xff\x25" + struct.pack("<i", 4096), 0x1000))
        self.assertIsNone(origins.direct_branch(b"\xff\x25" + struct.pack("<i", -100), 0x1000))
        self.assertIsNone(origins.direct_branch(b"\xff\x25\0\0\0\0" + bytes(8), 0x1000))

    def test_module_membership_requires_one_unambiguous_range(self):
        modules = [{"name": "a", "path": "fixture", "base": 100, "size": 50}]
        self.assertEqual(origins.module_at(149, modules)["offset"], 49)
        self.assertIsNone(origins.module_at(150, modules))
        self.assertIsNone(origins.module_at(120, modules + modules))


class OriginsTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.manifest_path, self.image_path = support.create_fixture(self.root)
        self.prepared = origins.sample.prepare(self.manifest_path, self.image_path)
        self.baseline = {"pid": 1234, "start_filetime": 132000000000000000,
                         "image_path": str(self.image_path),
                         "game_disk_sha256": self.prepared["image_sha256"],
                         "manifest_sha256": self.prepared["manifest_sha256"],
                         "game": {"base": 0x140000000, "size": 0x2000, "path": str(self.image_path)}}
        sleep_patch = mock.patch.object(origins.time, "sleep", return_value=None)
        sleep_patch.start()
        self.addCleanup(sleep_patch.stop)

    def inspect(self, api, baseline=None, pid=1234):
        report = origins.inspect(self.prepared, pid, baseline or self.baseline, api)
        self.assertTrue(api.closed)
        self.assertEqual(api.opened, (pid, 0x0410))
        return report

    def test_two_declared_seeds_raw_offset_three_and_false_readiness(self):
        self.assertEqual(origins.SEEDS, {"application_consume": 0, "raw_receive_call": 3})
        api = FakeOrigins(self.prepared)
        report = self.inspect(api)
        self.assertEqual(report["errors"], [])
        self.assertTrue(report["identity_validated"])
        self.assertTrue(report["stable"])
        self.assertEqual(len(report["seeds"]), 2)
        self.assertEqual(set(api.seed_counts.values()), {2})
        self.assertEqual(len(api.target_reads), 4)
        self.assertEqual(report["seeds"][1]["branch"]["instruction_address"],
                         api.base + self.prepared["signatures"]["raw_receive_call"][0] + 3)
        for key in ("game_memory_written", "game_paused", "remote_functions_called",
                    "installation_ready", "live_installation_tested", "live_protection_verified"):
            self.assertIs(report[key], False)

    def test_three_nodes_maximum_and_256_byte_reads(self):
        api = FakeOrigins(self.prepared)
        a, b, c, d = 0x200000, 0x210000, 0x220000, 0x230000
        for source, target in ((a, b), (b, c), (c, d)):
            api.blocks[source] = jump(source, target).ljust(256, b" ")
        api.blocks[d] = b"FOURTH NODE MUST NOT BE READ".ljust(256, b" ")
        nodes = origins.walk_target(api, a, [])
        self.assertEqual(len(nodes), 3)
        self.assertEqual(api.region_queries, [a, b, c])
        self.assertEqual(len(api.target_reads), 6)
        self.assertTrue(all(length == 256 for _, length in api.target_reads))
        self.assertNotIn(d, api.region_queries)
        self.assertTrue(nodes[-1]["trace_limit_reached"])

    def test_cycle_unreadable_failed_or_unstable_target_rejected(self):
        for scenario in ("cycle", "unreadable", "read_failed", "unstable"):
            api = FakeOrigins(self.prepared)
            target = api.target_a
            if scenario == "cycle":
                api.blocks[target] = jump(target, target).ljust(256, b" ")
            elif scenario == "unreadable":
                api.region_overrides[target] = {"protect": 0x101}
            elif scenario == "read_failed":
                api.failed_target = target
            else:
                api.unstable_target = target
            with self.subTest(scenario=scenario):
                report = self.inspect(api)
                self.assertFalse(report["stable"])
                nodes = report["seeds"][0]["targets"]
                self.assertEqual(nodes[-1]["status"], "not_readable" if scenario == "unreadable" else scenario)

    def test_region_tail_is_clipped_and_no_search_after_unrecognized_entry(self):
        api = FakeOrigins(self.prepared)
        api.region_overrides[api.target_a] = {"size": 12}
        # Branch bytes later in the data cannot trigger scanning.
        api.blocks[api.target_a] = b"DATA!!" + jump(api.target_a + 6, api.target_b) + b" "
        nodes = origins.walk_target(api, api.target_a, [])
        self.assertEqual(len(nodes), 1)
        self.assertIsNone(nodes[0]["entry_branch"])
        self.assertEqual(api.target_reads, [(api.target_a, 12), (api.target_a, 12)])

    def test_unstable_seed_prevents_success_claim(self):
        api = FakeOrigins(self.prepared)
        api.unstable_seed = api.base + self.prepared["signatures"]["application_consume"][0]
        report = self.inspect(api)
        self.assertFalse(report["stable"])
        self.assertFalse(report["seeds"][0]["stable"])

    def test_identity_pid_start_base_hashes_path_and_header_mismatch(self):
        for field in ("pid", "start_filetime", "base", "game_disk_sha256", "manifest_sha256", "path", "header",
                      "baseline_image_path", "baseline_game_path"):
            baseline = copy.deepcopy(self.baseline)
            api = FakeOrigins(self.prepared)
            if field in ("pid", "start_filetime"):
                baseline[field] += 1
            elif field == "base":
                baseline["game"]["base"] += 0x1000
            elif field in ("game_disk_sha256", "manifest_sha256"):
                baseline[field] = "0" * 64
            elif field in ("path", "baseline_image_path", "baseline_game_path"):
                other = self.root / "other"
                other.mkdir(exist_ok=True)
                image = other / "DarkSoulsIII.exe"
                image.write_bytes(self.image_path.read_bytes())
                if field == "path":
                    api.query_path = str(image)
                elif field == "baseline_image_path":
                    baseline["image_path"] = str(image)
                else:
                    baseline["game"]["path"] = str(image)
            else:
                header = bytearray(api.header)
                struct.pack_into("<I", header, 0x88, 42)
                api.header = bytes(header)
            with self.subTest(field=field):
                report = self.inspect(api, baseline)
                self.assertTrue(report["errors"])
                self.assertFalse(report["identity_validated"])
                self.assertEqual(report["seeds"], [])

    def test_cli_report_is_new_and_inputs_are_unchanged(self):
        baseline_path = self.root / "baseline.json"
        baseline_path.write_text(json.dumps(self.baseline), encoding="utf-8")
        before = {path: path.read_bytes() for path in self.root.iterdir()}
        report_path = self.root / "origin.json"
        options = ["--pid", "1234", "--manifest", str(self.manifest_path), "--image", str(self.image_path),
                   "--baseline", str(baseline_path), "--report", str(report_path)]
        with mock.patch.object(origins, "OriginApi", return_value=FakeOrigins(self.prepared)), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(origins.main(options), 0)
        self.assertEqual(before, {path: path.read_bytes() for path in before})
        with mock.patch.object(origins, "OriginApi", side_effect=AssertionError("must not reopen")), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(origins.main(options), 2)
            for source in before:
                options[-1] = str(source)
                self.assertEqual(origins.main(options), 2)
        self.assertEqual(before, {path: path.read_bytes() for path in before})


if __name__ == "__main__":
    unittest.main(verbosity=2)
