"""Synthetic, non-executable offline audit fixtures; no game files or processes."""
import contextlib
import copy
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import struct
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / "tools" / "audit_game_signatures.py"
SPEC = importlib.util.spec_from_file_location("signature_auditor_under_test", SCRIPT)
audit = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(audit)


def pe_fixture():
    """PE32+ with a read-only data section containing only ASCII fixture text."""
    image = bytearray(0x600)
    image[:2] = b"MZ"
    struct.pack_into("<I", image, 0x3C, 0x80)
    image[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", image, 0x84, 0x8664, 1, 123456, 0, 0, 0xF0, 0)
    optional = 0x98
    struct.pack_into("<H", image, optional, 0x20B)
    struct.pack_into("<II", image, optional + 56, 0x2000, 0x200)
    struct.pack_into("<I", image, optional + 108, 16)
    section = optional + 0xF0
    image[section:section + 8] = b".fixture"
    struct.pack_into("<IIII", image, section + 8, 0x800, 0x1000, 0x400, 0x200)
    struct.pack_into("<I", image, section + 36, 0x40000040)  # DATA + READ; no executable flag.
    return image


def bundle_fixture():
    manifest = {"timestamp": 123456, "image_size": 0x2000,
                "source_manifest_sha256": "0" * 64, "hooks": {}, "probes": [],
                "raw_call": {"rva": 0x1200, "original_hex": b"RAW TEXT".hex()}}
    image = pe_fixture()
    for index, name in enumerate(audit.PROBE_NAMES):
        payload = ("TEXT%04d" % index).encode("ascii")
        rva = 0x1000 + index * 16
        manifest["probes"].append({"name": name, "rva": rva, "expected_hex": payload.hex()})
        image[0x200 + index * 16:0x208 + index * 16] = payload
        if name in audit.HOOK_NAMES:
            template = payload + b"OFFLINE METADATA FIXTURE!"
            manifest["hooks"][name] = {
                "site_rva": rva, "original_hex": payload.hex(), "probe_hex": payload.hex(),
                "trampoline_hex": template.hex(),
                "trampoline_sha256": hashlib.sha256(template).hexdigest(),
                "metadata": {"stolen_bytes": len(payload), "function_end": len(payload),
                             "unwind_offset": 16, "table_offset": 20, "table_count": 1,
                             "instructions": [{"offset": 0, "size": len(payload), "text": "ASCII fixture data"}],
                             "installation_ready": False}}
    image[0x400:0x408] = b"RAW TEXT"
    source = {"format": 2, "installation_ready": False, "live_protection_verified": False,
              "probes": copy.deepcopy(manifest["probes"]),
              "hook_templates": copy.deepcopy(manifest["hooks"])}
    source_bytes = json.dumps(source, indent=2).encode("utf-8")
    manifest["source_manifest_sha256"] = hashlib.sha256(source_bytes).hexdigest()
    fixed = audit.fixed_signatures(manifest)
    archive = {"checks": [
        {"name": name, "rva": rva, "expected_hex": expected.hex(), "observed_hex": expected.hex(),
         "match": True, "stable": True} for name, (rva, expected) in fixed.items()],
        "all_signatures_match": True, "live_installation_tested": False,
        "read_only": True, "game_memory_written": False,
        "game_paused": False, "remote_functions_called": False}
    return manifest, source, source_bytes, archive, bytes(image)


def table_fixture(manifest):
    lines, probes, hooks = [], [], []

    def array(name, data):
        lines.append("static const u8 " + name + "[]={" +
                     ",".join("0x%02x" % value for value in data) + "};")

    for index, row in enumerate(manifest["probes"]):
        name = "probe_%d" % index
        data = bytes.fromhex(row["expected_hex"])
        array(name, data)
        probes.append('{"%s",%du,%s,%du}' % (row["name"], row["rva"], name, len(data)))
    lines.append("static const GameProbe game_probes[]={" + ",".join(probes) + "};")
    for index, (name, hook) in enumerate(manifest["hooks"].items()):
        original, image, boundaries = "original_%d" % index, "image_%d" % index, "bound_%d" % index
        original_data, image_data = bytes.fromhex(hook["original_hex"]), bytes.fromhex(hook["trampoline_hex"])
        meta = hook["metadata"]
        array(original, original_data)
        array(image, image_data)
        array(boundaries, bytes(row["offset"] for row in meta["instructions"]))
        hooks.append('{"%s",%du,%s,%du,%s,%du,%du,%du,%s,%du}' % (
            name, hook["site_rva"], original, len(original_data), image, len(image_data),
            meta["function_end"], meta["table_offset"], boundaries, len(meta["instructions"])))
    lines.append("static const GameHookTemplate game_hooks[]={" + ",".join(hooks) + "};")
    return "\n".join(lines)


class PeTests(unittest.TestCase):
    def test_file_backed_mapping_and_zero_fill_boundary(self):
        pe = audit.PE64(bytes(pe_fixture()))
        self.assertEqual(pe.file_range(0x1000, 8), 0x200)
        self.assertEqual(pe.file_range(0x13FC, 4), 0x5FC)
        self.assertIsNone(pe.file_range(0x13FC, 5))
        self.assertIsNone(pe.file_range(0x1600, 8))
        self.assertIsNone(pe.file_range(0x3000, 8))
        self.assertIsNone(pe.file_range(0x1FF, 2))

    def test_truncated_headers_and_section_data(self):
        image = bytes(pe_fixture())
        for length in (0, 63, 100, 180, 410, 800):
            with self.subTest(length=length), self.assertRaises(audit.AuditError):
                audit.PE64(image[:length])

    def test_invalid_machine_magic_directory_count_and_nt_offset(self):
        mutations = (("<H", 0x84, 0x14C), ("<H", 0x98, 0x10B),
                     ("<I", 0x98 + 108, 64), ("<I", 0x3C, 0xFFFFFFF0),
                     ("<H", 0x86, 97), ("<I", 0x98 + 60, 400))
        for fmt, offset, value in mutations:
            image = pe_fixture()
            struct.pack_into(fmt, image, offset, value)
            with self.subTest(offset=offset, value=value), self.assertRaises(audit.AuditError):
                audit.PE64(bytes(image))

    def test_section_virtual_overflow(self):
        image = pe_fixture()
        struct.pack_into("<I", image, 0x98 + 56, 0xFFFFFFFF)
        struct.pack_into("<II", image, 0x188 + 8, 0x100, 0xFFFFFFF0)
        with self.assertRaises(audit.AuditError):
            audit.PE64(bytes(image))

    def test_raw_overflow_and_virtual_raw_overlaps(self):
        image = pe_fixture()
        struct.pack_into("<II", image, 0x188 + 16, 0x400, 0xFFFFFF00)
        with self.assertRaises(audit.AuditError):
            audit.PE64(bytes(image))
        for rva, raw_offset in ((0x1300, 0x600), (0x1800, 0x300)):
            image = pe_fixture() + bytearray(0x200)
            struct.pack_into("<H", image, 0x86, 2)
            struct.pack_into("<IIII", image, 0x1B0 + 8, 0x100, rva, 0x100, raw_offset)
            with self.subTest(rva=rva), self.assertRaises(audit.AuditError):
                audit.PE64(bytes(image))

    def test_sections_cannot_alias_headers(self):
        for field_offset in (0x188 + 12, 0x188 + 20):
            image = pe_fixture()
            struct.pack_into("<I", image, field_offset, 0x100)
            with self.subTest(field=field_offset), self.assertRaises(audit.AuditError):
                audit.PE64(bytes(image))


class AuditTests(unittest.TestCase):
    def setUp(self):
        self.manifest, self.source, self.source_bytes, self.archive, self.image = bundle_fixture()
        self.fixed = audit.fixed_signatures(self.manifest)

    def test_seventeen_disk_checks_match_without_readiness_claim(self):
        rows = audit.compare_disk(audit.PE64(self.image), self.fixed)
        self.assertEqual(len(rows), 17)
        self.assertTrue(all(row["status"] == "match" for row in rows))
        self.assertFalse(any("hex" in key for row in rows for key in row))

    def test_disk_mismatch_and_unmapped_do_not_generate_replacement(self):
        image = bytearray(self.image)
        image[0x201] ^= 1
        fixed = dict(self.fixed)
        fixed["weapon_lookup"] = (0x1600, b"ASCII")
        rows = {row["name"]: row for row in audit.compare_disk(audit.PE64(bytes(image)), fixed)}
        self.assertEqual(rows["application_consume"]["status"], "mismatch")
        self.assertEqual(rows["application_consume"]["first_difference"], 1)
        self.assertEqual(rows["weapon_lookup"]["status"], "unmapped")

    def test_malformed_signature_and_boolean_integer_rejected(self):
        for invalid in ("", "0", "GG", "AA " , "00" * 65, False):
            manifest = copy.deepcopy(self.manifest)
            manifest["probes"][0]["expected_hex"] = invalid
            with self.subTest(value=repr(invalid)), self.assertRaises(audit.AuditError):
                audit.fixed_signatures(manifest)
        for field in ("timestamp", "image_size"):
            manifest = copy.deepcopy(self.manifest)
            manifest[field] = True
            with self.assertRaises(audit.AuditError):
                audit.fixed_signatures(manifest)
        self.manifest["probes"][0]["rva"] = False
        with self.assertRaises(audit.AuditError):
            audit.fixed_signatures(self.manifest)

    def test_fixed_names_duplicates_bounds_and_hook_digest(self):
        cases = []
        duplicate = copy.deepcopy(self.manifest)
        duplicate["probes"][1]["name"] = duplicate["probes"][0]["name"]
        cases.append(duplicate)
        out_of_bounds = copy.deepcopy(self.manifest)
        out_of_bounds["probes"][0]["rva"] = 0x1FFF
        cases.append(out_of_bounds)
        overflow = copy.deepcopy(self.manifest)
        overflow["probes"][0]["rva"] = 0xFFFFFFFE
        cases.append(overflow)
        digest = copy.deepcopy(self.manifest)
        digest["hooks"]["application_consume"]["trampoline_sha256"] = "0" * 64
        cases.append(digest)
        for index, manifest in enumerate(cases):
            with self.subTest(index=index), self.assertRaises(audit.AuditError):
                audit.fixed_signatures(manifest)

    def test_archive_missing_duplicate_and_false_claim(self):
        self.archive["checks"] = [row for row in self.archive["checks"] if row["name"] != "weapon_lookup"]
        self.archive["checks"].append(copy.deepcopy(self.archive["checks"][0]))
        self.archive["checks"][0]["observed_hex"] = b"DIFFDATA".hex()
        result = audit.compare_archive(self.archive, self.fixed)
        self.assertEqual(result["missing"], ["weapon_lookup"])
        self.assertEqual(result["duplicates"], ["application_consume"])
        self.assertFalse(result["checks"][0]["recorded_match_consistent"])
        self.assertFalse(result["recorded_global_claim_consistent"])
        self.assertFalse(result["all_fixed_checks_match_and_consistent"])

    def test_archive_expected_rva_and_schema_disagreement(self):
        self.archive["checks"][0]["rva"] += 1
        result = audit.compare_archive(self.archive, self.fixed)
        self.assertFalse(result["checks"][0]["reference_consistent"])
        self.archive["checks"][0]["match"] = 1
        with self.assertRaises(audit.AuditError):
            audit.compare_archive(self.archive, self.fixed)

    def test_lineage_hash_and_independent_object_comparison(self):
        result = audit.compare_lineage(self.manifest, self.source, self.source_bytes)
        self.assertTrue(result["hash_matches"])
        self.assertEqual(result["object_mismatches"], [])
        self.source["probes"][0]["rva"] += 1
        changed = json.dumps(self.source).encode("utf-8")
        result = audit.compare_lineage(self.manifest, self.source, changed)
        self.assertFalse(result["hash_matches"])
        self.assertEqual(result["object_mismatches"], ["probe:application_consume"])

    def test_generated_table_byte_and_metadata_tamper(self):
        tables = table_fixture(self.manifest)
        self.assertTrue(audit.compare_tables(tables, self.manifest)["consistent"])
        changed = tables.replace("0x54", "0x55", 1)
        result = audit.compare_tables(changed, self.manifest)
        self.assertFalse(result["consistent"])
        self.assertIn("probe_disagreement:application_consume", result["errors"])
        changed = tables.replace("bound_0,1u", "bound_0,2u", 1)
        self.assertIn("hook_disagreement:application_consume",
                      audit.compare_tables(changed, self.manifest)["errors"])
        changed = tables + "\n" + tables.splitlines()[0]
        self.assertFalse(audit.compare_tables(changed, self.manifest)["consistent"])

    def write_bundle(self, root):
        files = [root / name for name in ("manifest.json", "source.json", "tables.inc", "archive.json", "sample.pe")]
        files[0].write_text(json.dumps(self.manifest), encoding="utf-8")
        files[1].write_bytes(self.source_bytes)
        files[2].write_text(table_fixture(self.manifest), encoding="utf-8")
        files[3].write_text(json.dumps(self.archive), encoding="utf-8")
        files[4].write_bytes(self.image)
        return files

    def test_cli_writes_only_requested_report_and_preserves_inputs(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            files = self.write_bundle(root)
            before = {path: path.read_bytes() for path in files}
            report = root / "requested-report.json"
            options = [item for flag, path in zip(("manifest", "source-manifest", "tables", "archive", "image"), files)
                       for item in ("--" + flag, str(path))]
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(audit.main(options + ["--report", str(report)]), 0)
            result = json.loads(report.read_text(encoding="utf-8"))
            self.assertEqual(len(result["disk"]["checks"]), 17)
            self.assertTrue(all(value is False for value in result["readiness"].values()))
            self.assertEqual(set(root.iterdir()), set(files + [report]))
            self.assertEqual(before, {path: path.read_bytes() for path in files})

    def test_cli_diagnostic_mismatch_is_success_and_hardlink_output_is_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            files = self.write_bundle(root)
            image = bytearray(files[4].read_bytes())
            image[0x200] ^= 1
            files[4].write_bytes(image)
            before = {path: path.read_bytes() for path in files}
            options = [item for flag, path in zip(("manifest", "source-manifest", "tables", "archive", "image"), files)
                       for item in ("--" + flag, str(path))]
            report = root / "mismatch.json"
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(audit.main(options + ["--report", str(report)]), 0)
            result = json.loads(report.read_text(encoding="utf-8"))
            self.assertEqual(result["disk"]["checks"][0]["status"], "mismatch")
            alias = root / "input-alias.json"
            try:
                os.link(files[0], alias)
            except OSError:
                self.skipTest("Filesystem does not support temporary hardlink fixture")
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(audit.main(options + ["--report", str(alias)]), 2)
            self.assertEqual(before, {path: path.read_bytes() for path in files})
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(audit.main(options + ["--report", str(files[0])]), 2)
            self.assertEqual(before, {path: path.read_bytes() for path in files})

    def test_duplicate_json_keys_and_bounded_file_read(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "input.json"
            path.write_text('{"x":1,"x":2}', encoding="utf-8")
            with self.assertRaises(audit.AuditError):
                audit.load_json(path)
            with self.assertRaises(audit.AuditError):
                audit.read_bounded(path, 5)


if __name__ == "__main__":
    unittest.main(verbosity=2)
