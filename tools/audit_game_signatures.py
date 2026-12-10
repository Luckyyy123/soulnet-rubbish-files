#!/usr/bin/env python3
"""Read-only, fixed-location offline signature audit (Python standard library).

Exit 0: a complete diagnostic report was written, including compatibility
mismatches. Exit 2: invalid input/schema/PE, I/O error, or unsafe report path.
This tool never accesses processes, searches alternate RVAs, or prepares fixes.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

MAX_IMAGE_BYTES = 256 * 1024 * 1024
MAX_DOCUMENT_BYTES = 16 * 1024 * 1024
UINT32_MAX = 0xFFFFFFFF
PROBE_NAMES = (
    "application_consume", "connection_create", "connection_remove",
    "connection_bulk_clear", "message_ingress", "identity_acquire",
    "identity_release", "identity_serialize", "session_retain", "session_release",
    "mutex_enter", "mutex_leave", "packet01_constructor", "packet18_constructor",
    "packet46_parser", "weapon_lookup",
)
HOOK_NAMES = PROBE_NAMES[:5]
RAW_NAME = "raw_receive_call"


class AuditError(ValueError):
    """A bounded input cannot be interpreted safely."""


def require(condition, message):
    if not condition:
        raise AuditError(message)


def integer(value, label, minimum=0, maximum=UINT32_MAX):
    require(type(value) is int and minimum <= value <= maximum,
            f"{label}: expected bounded integer (Boolean is not an integer)")
    return value


def object_value(value, label):
    require(type(value) is dict, f"{label}: expected object")
    return value


def signature(value, label, maximum=64):
    require(type(value) is str and 0 < len(value) <= maximum * 2 and
            len(value) % 2 == 0 and re.fullmatch(r"[0-9a-fA-F]+", value) is not None,
            f"{label}: expected nonempty even hexadecimal string, at most {maximum} bytes")
    return bytes.fromhex(value)


def checked_end(start, size, label, limit=UINT32_MAX):
    integer(start, label + " start")
    integer(size, label + " size")
    end = start + size
    require(end <= limit, f"{label}: range exceeds bound or overflows")
    return end


def read_bounded(path, maximum):
    path = Path(path)
    require(path.is_file(), f"Input is not a regular file: {path}")
    require(path.stat().st_size <= maximum, f"Input exceeds size limit: {path}")
    with path.open("rb") as stream:
        data = stream.read(maximum + 1)
    require(len(data) <= maximum, f"Input grew beyond size limit: {path}")
    return data


def load_json(path):
    def pairs(items):
        result = {}
        for key, value in items:
            require(key not in result, f"Duplicate JSON object key: {key}")
            result[key] = value
        return result

    def constant(_value):
        raise AuditError("Nonfinite JSON number is not supported")

    data = read_bounded(path, MAX_DOCUMENT_BYTES)
    value = json.loads(data.decode("utf-8-sig"), object_pairs_hook=pairs,
                       parse_constant=constant)
    return object_value(value, str(path)), data


def fixed_signatures(manifest):
    object_value(manifest, "manifest")
    image_size = integer(manifest.get("image_size"), "image_size", 1)
    integer(manifest.get("timestamp"), "timestamp")
    source_hash = manifest.get("source_manifest_sha256")
    require(type(source_hash) is str and re.fullmatch(r"[0-9a-fA-F]{64}", source_hash),
            "source_manifest_sha256: expected SHA256 string")
    probes = manifest.get("probes")
    require(type(probes) is list and len(probes) == 16, "Expected exactly 16 fixed probes")
    result = {}
    for probe in probes:
        object_value(probe, "probe")
        name = probe.get("name")
        require(type(name) is str and name in PROBE_NAMES and name not in result,
                "Probe names must be unique members of the fixed set")
        data = signature(probe.get("expected_hex"), f"{name}.expected_hex")
        rva = integer(probe.get("rva"), f"{name}.rva")
        checked_end(rva, len(data), name, image_size)
        result[name] = (rva, data)
    require(set(result) == set(PROBE_NAMES), "Missing fixed probe name")
    hooks = object_value(manifest.get("hooks"), "hooks")
    require(set(hooks) == set(HOOK_NAMES), "Expected exactly five fixed hook objects")
    for name, hook in hooks.items():
        object_value(hook, name)
        rva = integer(hook.get("site_rva"), name + ".site_rva")
        original = signature(hook.get("original_hex"), name + ".original_hex")
        probe = signature(hook.get("probe_hex"), name + ".probe_hex")
        image = signature(hook.get("trampoline_hex"), name + ".template")
        require((rva, probe) == result[name], f"{name}: hook/probe disagreement")
        require(probe.startswith(original), f"{name}: original is not probe prefix")
        meta = object_value(hook.get("metadata"), name + ".metadata")
        require(type(meta.get("installation_ready")) is bool,
                name + ": installation_ready must be Boolean")
        require(integer(meta.get("stolen_bytes"), name + ".stolen_bytes", 1, 64) == len(original),
                name + ": original length disagrees with metadata")
        integer(meta.get("function_end"), name + ".function_end", len(original), len(image))
        integer(meta.get("unwind_offset"), name + ".unwind_offset", 0, len(image))
        table = integer(meta.get("table_offset"), name + ".table_offset", 0, len(image))
        count = integer(meta.get("table_count"), name + ".table_count", 1, 64)
        require(table + 12 * count <= len(image), name + ": metadata table out of bounds")
        instructions = meta.get("instructions")
        require(type(instructions) is list and 0 < len(instructions) <= 64,
                name + ": invalid instruction-boundary metadata")
        end = 0
        for instruction in instructions:
            object_value(instruction, name + ".instruction")
            require(integer(instruction.get("offset"), name + ".offset", 0, 63) == end,
                    name + ": noncontiguous instruction metadata")
            end += integer(instruction.get("size"), name + ".instruction_size", 1, 15)
        require(end == len(original), name + ": boundaries do not cover original range")
        digest = hook.get("trampoline_sha256")
        require(type(digest) is str and hashlib.sha256(image).hexdigest() == digest.lower(),
                name + ": stored template digest disagrees")
    raw = object_value(manifest.get("raw_call"), "raw_call")
    raw_data = signature(raw.get("original_hex"), "raw_call.original_hex")
    raw_rva = integer(raw.get("rva"), "raw_call.rva")
    checked_end(raw_rva, len(raw_data), RAW_NAME, image_size)
    result[RAW_NAME] = (raw_rva, raw_data)
    return result


class PE64:
    """Bounded file-backed mapping only; no executable loading or decoding."""
    def __init__(self, data):
        require(type(data) is bytes and 64 <= len(data) <= MAX_IMAGE_BYTES,
                "PE file length outside bounds")
        self.data = data

        def unpack(fmt, offset):
            length = struct.calcsize(fmt)
            require(0 <= offset and offset + length <= len(data), "Truncated PE header")
            return struct.unpack_from(fmt, data, offset)

        require(data[:2] == b"MZ", "Missing DOS signature")
        nt = unpack("<I", 0x3C)[0]
        require(nt >= 64 and nt + 24 <= len(data), "Invalid NT header offset")
        require(data[nt:nt + 4] == b"PE\0\0", "Missing NT signature")
        machine, count, self.timestamp, _, _, optional_size, _ = unpack("<HHIIIHH", nt + 4)
        require(machine == 0x8664, "PE machine must be AMD64")
        require(1 <= count <= 96, "Section count outside bounds")
        optional = nt + 24
        require(112 <= optional_size <= 4096 and optional + optional_size <= len(data),
                "Truncated or undersized PE32+ optional header")
        require(unpack("<H", optional)[0] == 0x20B, "Optional header must be PE32+")
        directories = unpack("<I", optional + 108)[0]
        require(directories <= 64 and 112 + directories * 8 <= optional_size,
                "Data-directory count exceeds optional header bounds")
        self.image_size, self.header_size = unpack("<II", optional + 56)
        table = optional + optional_size
        table_end = table + count * 40
        require(table_end <= len(data) and table_end <= self.header_size <= len(data),
                "Section table or SizeOfHeaders outside file")
        require(self.header_size <= self.image_size <= UINT32_MAX,
                "SizeOfImage smaller than headers")
        self.sections = []
        raw_ranges, virtual_ranges = [], []
        for index in range(count):
            entry = table + index * 40
            virtual_size, rva, raw_size, raw_offset = unpack("<IIII", entry + 8)
            span = max(virtual_size, raw_size)
            end = checked_end(rva, span, "section virtual range", self.image_size)
            require(span == 0 or rva >= self.header_size, "Section overlaps virtual headers")
            if span:
                virtual_ranges.append((rva, end))
            if raw_size:
                raw_end = checked_end(raw_offset, raw_size, "section raw range", len(data))
                require(raw_offset >= self.header_size, "Section overlaps file headers")
                raw_ranges.append((raw_offset, raw_end))
            self.sections.append((rva, virtual_size, raw_offset, raw_size))
        for ranges in (raw_ranges, virtual_ranges):
            ranges.sort()
            require(all(left[1] <= right[0] for left, right in zip(ranges, ranges[1:])),
                    "Overlapping PE section ranges")

    def file_range(self, rva, size):
        end = checked_end(rva, size, "fixed signature RVA")
        if end > self.image_size:
            return None
        if rva < self.header_size:
            return rva if end <= self.header_size else None
        for start, _virtual_size, offset, raw_size in self.sections:
            if start <= rva and end <= start + raw_size:
                return offset + rva - start
        return None


def first_difference(left, right):
    for index, (a, b) in enumerate(zip(left, right)):
        if a != b:
            return index
    return min(len(left), len(right)) if len(left) != len(right) else None


def compare_disk(pe, signatures):
    rows = []
    for name, (rva, expected) in signatures.items():
        offset = pe.file_range(rva, len(expected))
        row = {"name": name, "rva": rva, "length": len(expected),
               "status": "unmapped", "first_difference": None}
        if offset is not None:
            observed = pe.data[offset:offset + len(expected)]
            row.update(status="match" if observed == expected else "mismatch",
                       first_difference=first_difference(expected, observed), file_offset=offset)
        rows.append(row)
    return rows


def canonical(value):
    return json.dumps(value, ensure_ascii=True, sort_keys=True, separators=(",", ":"))


def compare_lineage(manifest, source, source_bytes):
    for key in ("installation_ready", "live_protection_verified"):
        if key in source:
            require(type(source[key]) is bool, "Source " + key + " must be Boolean")
    probes = source.get("probes")
    require(type(probes) is list and len(probes) <= 128, "Source probe list invalid")
    source_probes = {}
    for row in probes:
        object_value(row, "source probe")
        name = row.get("name")
        require(type(name) is str and name not in source_probes, "Source probe names invalid/duplicate")
        source_probes[name] = row
    source_hooks = object_value(source.get("hook_templates"), "source hook_templates")
    mismatches = []
    for row in manifest["probes"]:
        if canonical(row) != canonical(source_probes.get(row["name"])):
            mismatches.append("probe:" + row["name"])
    for name, hook in manifest["hooks"].items():
        if canonical(hook) != canonical(source_hooks.get(name)):
            mismatches.append("hook:" + name)
    actual_hash = hashlib.sha256(source_bytes).hexdigest()
    return {"source_manifest_sha256": actual_hash,
            "hash_matches": actual_hash == manifest["source_manifest_sha256"].lower(),
            "object_mismatches": mismatches,
            "source_installation_ready_recorded": source.get("installation_ready"),
            "source_live_protection_verified_recorded": source.get("live_protection_verified")}


def compare_tables(text, manifest):
    errors, arrays = [], {}
    for match in re.finditer(r"static const u8 (\w+)\[\]\s*=\s*\{([^}]*)\};", text):
        name, content = match.groups()
        if name in arrays:
            errors.append("duplicate_array:" + name)
        tokens = [token.strip() for token in content.split(",") if token.strip()]
        if len(tokens) > 4096 or any(re.fullmatch(r"0x[0-9a-fA-F]{1,2}", token) is None for token in tokens):
            errors.append("invalid_array:" + name)
            continue
        arrays[name] = bytes(int(token, 16) for token in tokens)

    def rows(table_type, name, pattern):
        matches = list(re.finditer(r"static const " + table_type + " " + name +
                                  r"\[\]\s*=\s*\{(.+?)\};", text, re.DOTALL))
        if len(matches) != 1:
            errors.append("missing_or_duplicate_table:" + name)
            return []
        contents = matches[0].group(1)
        found = list(re.finditer(pattern, contents))
        remainder = re.sub(pattern, "", contents)
        if remainder.strip(" \t\r\n,"):
            errors.append("unrecognized_rows:" + name)
        return [entry.groups() for entry in found]

    probe_rows = rows("GameProbe", "game_probes",
                      r'\{"([^"\r\n]+)",(\d+)u,(\w+),(\d+)u\}')
    seen = set()
    by_name = {row["name"]: row for row in manifest["probes"]}
    for name, rva, array, size in probe_rows:
        expected = by_name.get(name)
        if name in seen:
            errors.append("duplicate_probe:" + name)
        seen.add(name)
        if expected is None or (int(rva), int(size), arrays.get(array)) != (
                expected["rva"], len(bytes.fromhex(expected["expected_hex"])),
                bytes.fromhex(expected["expected_hex"])):
            errors.append("probe_disagreement:" + name)
    if seen != set(PROBE_NAMES) or len(probe_rows) != 16:
        errors.append("fixed_probe_set_disagreement")
    hook_rows = rows("GameHookTemplate", "game_hooks",
                     r'\{"([^"\r\n]+)",(\d+)u,(\w+),(\d+)u,(\w+),(\d+)u,'
                     r'(\d+)u,(\d+)u,(\w+),(\d+)u\}')
    seen = set()
    for name, rva, original, size, image, image_size, continuation, table, boundaries, count in hook_rows:
        hook = manifest["hooks"].get(name)
        if name in seen:
            errors.append("duplicate_hook:" + name)
        seen.add(name)
        if hook is None:
            errors.append("unknown_hook:" + name)
            continue
        meta = hook["metadata"]
        actual = (int(rva), arrays.get(original), int(size), arrays.get(image), int(image_size),
                  int(continuation), int(table), arrays.get(boundaries), int(count))
        expected = (hook["site_rva"], bytes.fromhex(hook["original_hex"]), meta["stolen_bytes"],
                    bytes.fromhex(hook["trampoline_hex"]), len(bytes.fromhex(hook["trampoline_hex"])),
                    meta["function_end"], meta["table_offset"],
                    bytes(row["offset"] for row in meta["instructions"]), len(meta["instructions"]))
        if actual != expected:
            errors.append("hook_disagreement:" + name)
    if seen != set(HOOK_NAMES) or len(hook_rows) != 5:
        errors.append("fixed_hook_set_disagreement")
    return {"probe_rows": len(probe_rows), "hook_rows": len(hook_rows),
            "consistent": not errors, "errors": errors,
            "scope": "Fixed probes and hook template metadata only; gateway provenance is outside this comparison."}


def compare_archive(archive, signatures):
    checks = archive.get("checks")
    require(type(checks) is list and len(checks) <= 128, "Archive checks must be a bounded array")
    seen, duplicates, extras, rows = set(), [], [], []
    aggregate = True
    for check in checks:
        object_value(check, "archive check")
        name = check.get("name")
        require(type(name) is str and 0 < len(name) <= 80, "Archive check name invalid")
        rva = integer(check.get("rva"), "archive rva")
        expected = signature(check.get("expected_hex"), name + ".archive_expected")
        observed = signature(check.get("observed_hex"), name + ".archive_observed")
        require(type(check.get("match")) is bool, name + ": recorded match must be Boolean")
        if "stable" in check:
            require(type(check["stable"]) is bool, name + ": recorded stable must be Boolean")
        if name in seen:
            duplicates.append(name)
        seen.add(name)
        record_match = expected == observed
        fixed = signatures.get(name)
        if fixed is None:
            extras.append(name)
        reference_consistent = fixed == (rva, expected)
        status = "unknown_name" if fixed is None else ("match" if observed == fixed[1] else "mismatch")
        claims_consistent = check["match"] == record_match
        aggregate &= record_match and reference_consistent and claims_consistent
        rows.append({"name": name, "rva": rva, "length": len(observed),
                     "recorded_match": check["match"], "recomputed_record_match": record_match,
                     "recorded_match_consistent": claims_consistent,
                     "reference_consistent": reference_consistent, "status": status,
                     "first_difference": first_difference(fixed[1], observed) if fixed else None,
                     "stable_recorded_only": check.get("stable")})
    missing = sorted(set(signatures) - seen)
    aggregate = bool(aggregate and not missing and not duplicates and not extras)
    flags = {}
    for key in ("read_only", "game_memory_written", "game_paused", "remote_functions_called",
                "all_signatures_match", "live_installation_tested"):
        if key in archive:
            require(type(archive[key]) is bool, "Archive " + key + " must be Boolean")
            flags[key] = archive[key]
    historical_hash = archive.get("game_disk_sha256")
    if historical_hash is not None:
        require(type(historical_hash) is str and re.fullmatch(r"[0-9a-fA-F]{64}", historical_hash),
                "Archived game_disk_sha256 must be a SHA256 string")
    return {"evidence_kind": "Archived historical observations; no process was accessed.",
            "record_count": len(rows), "missing": missing, "duplicates": sorted(set(duplicates)),
            "extra_names": sorted(set(extras)), "checks": rows,
            "all_fixed_checks_match_and_consistent": aggregate,
            "recorded_flags": flags,
            "recorded_global_claim_consistent": (archive.get("all_signatures_match") == aggregate)
            if "all_signatures_match" in archive else None,
            "historical_game_disk_sha256_recorded_only": historical_hash}


def audit(manifest_path, source_path, tables_path, archive_path, image_path):
    manifest, _ = load_json(manifest_path)
    source, source_data = load_json(source_path)
    archive, _ = load_json(archive_path)
    signatures = fixed_signatures(manifest)
    tables = read_bounded(tables_path, MAX_DOCUMENT_BYTES).decode("utf-8-sig")
    image = read_bounded(image_path, MAX_IMAGE_BYTES)
    pe = PE64(image)
    disk_checks = compare_disk(pe, signatures)
    archive_report = compare_archive(archive, signatures)
    disk_hash = hashlib.sha256(image).hexdigest()
    historical_hash = archive_report["historical_game_disk_sha256_recorded_only"]
    return {"format": 1,
            "scope": "Read-only offline audit at declared fixed RVAs. No alternate search, repair, execution, process or memory access.",
            "manifest": {"probe_count": 16, "raw_call_count": 1, "fixed_check_count": 17,
                         "hook_count": 5, "timestamp": manifest["timestamp"], "image_size": manifest["image_size"],
                         "hook_readiness_recorded": {name: hook["metadata"]["installation_ready"]
                                                     for name, hook in manifest["hooks"].items()}},
            "lineage": compare_lineage(manifest, source, source_data),
            "generated_tables": compare_tables(tables, manifest),
            "archive": archive_report,
            "disk": {"evidence_kind": "Current explicitly selected file bytes only.",
                     "image_path": str(Path(image_path).resolve()), "file_bytes": len(image),
                     "sha256": disk_hash, "machine": "AMD64", "format": "PE32+",
                     "matches_historical_disk_hash": disk_hash == historical_hash.lower() if historical_hash else None,
                     "timestamp": pe.timestamp, "image_size": pe.image_size,
                     "timestamp_matches_manifest": pe.timestamp == manifest["timestamp"],
                     "image_size_matches_manifest": pe.image_size == manifest["image_size"],
                     "all_fixed_signatures_match": all(row["status"] == "match" for row in disk_checks),
                     "checks": disk_checks,
                     "limitations": "File matches cannot establish loaded memory, installed hooks, behavior, or live protection."},
            "readiness": {"installation_ready": False, "live_protection_verified": False,
                          "native_adapter_enabled": False, "live_memory_inspected": False}}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("manifest", "source-manifest", "tables", "archive", "image", "report"):
        parser.add_argument("--" + option, required=True, type=Path)
    args = parser.parse_args(argv)
    inputs = (args.manifest, args.source_manifest, args.tables, args.archive, args.image)
    try:
        target = args.report.resolve()
        for path in inputs:
            require(target != path.resolve(), "Report path must not replace an input")
            if target.exists() and path.exists():
                require(not target.samefile(path), "Report path aliases an input file")
        report = audit(*inputs)
        with args.report.open("w", encoding="utf-8", newline="\n") as stream:
            json.dump(report, stream, ensure_ascii=False, indent=2, allow_nan=False)
            stream.write("\n")
        print("Offline diagnostic report written. Installation and live verification remain false.")
        return 0
    except (AuditError, OSError, UnicodeError, ValueError, TypeError, KeyError, struct.error,
            RecursionError, RuntimeError) as error:
        print(f"Audit input/report error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
