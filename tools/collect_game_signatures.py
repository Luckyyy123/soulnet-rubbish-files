#!/usr/bin/env python3
"""Explicit-PID, fixed-scope, read-only Windows game signature collection.

Exit 0: identity and all 17 stable comparisons match; protection is unverified.
Exit 1: completed samples contain mismatch/instability/read failure.
Exit 2: invalid input/output selection. Exit 3: runtime identity/API failure.
Only a new explicitly requested report is written. No target code is executed.
"""
from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import time

import audit_game_signatures as offline

PROCESS_RIGHTS = 0x1010  # PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ
HEADER_LIMIT = 4096
SAMPLE_INTERVAL_SECONDS = 0.025
STILL_ACTIVE = 259
GAME_BASENAME = "darksoulsiii.exe"


class CollectionError(ValueError):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


def require(condition, code, message):
    if not condition:
        raise CollectionError(code, message)


def utc_now():
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")


def canonical_game_file(path):
    path = Path(path)
    require(path.name.casefold() == GAME_BASENAME, "image_name_rejected",
            "Only an explicitly selected DarkSoulsIII.exe is permitted")
    resolved = path.resolve(strict=True)
    require(resolved.is_file() and resolved.name.casefold() == GAME_BASENAME,
            "image_name_rejected", "Resolved image must be a regular DarkSoulsIII.exe file")
    return resolved


def same_canonical_path(left, right):
    return os.path.normcase(str(left)) == os.path.normcase(str(right))


def validate_report_path(report, inputs):
    report = Path(report)
    target = report.resolve()
    for source in inputs:
        source = Path(source)
        require(target != source.resolve(), "report_aliases_input", "Report must not replace an input")
        if target.exists() and source.exists():
            require(not target.samefile(source), "report_aliases_input", "Report aliases an input file")
    require(not report.exists() and not report.is_symlink(), "report_already_exists",
            "Report must be a new explicit path; existing reports are never overwritten")
    require(report.parent.is_dir(), "report_parent_missing", "Report parent directory does not exist")


def prepare(manifest_path, image_path):
    image_path = canonical_game_file(image_path)
    manifest, manifest_bytes = offline.load_json(manifest_path)
    signatures = offline.fixed_signatures(manifest)
    image_bytes = offline.read_bounded(image_path, offline.MAX_IMAGE_BYTES)
    disk = offline.PE64(image_bytes)
    require(disk.timestamp == manifest["timestamp"] and disk.image_size == manifest["image_size"],
            "disk_build_identity_mismatch", "Selected file timestamp/image size do not match manifest")
    return {"manifest": manifest, "signatures": signatures, "image_path": image_path,
            "image_sha256": hashlib.sha256(image_bytes).hexdigest(),
            "manifest_sha256": hashlib.sha256(manifest_bytes).hexdigest()}


def loaded_identity(header):
    require(type(header) is bytes and 64 <= len(header) <= HEADER_LIMIT,
            "loaded_header_invalid", "Loaded header sample outside bounded length")

    def value(fmt, offset):
        require(offset >= 0 and offset + struct.calcsize(fmt) <= len(header),
                "loaded_header_truncated", "Loaded PE header exceeds 4 KiB sample")
        return struct.unpack_from(fmt, header, offset)

    require(header[:2] == b"MZ", "loaded_header_invalid", "Loaded DOS signature is invalid")
    nt = value("<I", 0x3C)[0]
    require(nt >= 64 and nt + 24 <= len(header) and header[nt:nt + 4] == b"PE\0\0",
            "loaded_header_invalid", "Loaded NT header is invalid or outside bounded sample")
    machine, sections, timestamp, _, _, optional_size, _ = value("<HHIIIHH", nt + 4)
    optional = nt + 24
    require(machine == 0x8664 and 1 <= sections <= 96 and 112 <= optional_size <= 4096,
            "loaded_header_invalid", "Loaded image must be bounded AMD64 PE32+")
    require(optional + optional_size + 40 * sections <= len(header),
            "loaded_header_truncated", "Loaded section headers exceed bounded sample")
    require(value("<H", optional)[0] == 0x20B, "loaded_header_invalid", "Loaded image is not PE32+")
    size, headers = value("<II", optional + 56)
    require(optional + optional_size + 40 * sections <= headers <= size,
            "loaded_header_invalid", "Loaded header/image sizes are inconsistent")
    directories = value("<I", optional + 108)[0]
    require(directories <= 64 and 112 + 8 * directories <= optional_size,
            "loaded_header_invalid", "Loaded directory count exceeds optional header")
    return {"machine": "AMD64", "format": "PE32+", "timestamp": timestamp, "image_size": size}


class NativeApi:
    """Only the explicitly listed read/query functions are bound."""
    def __init__(self):
        require(sys.platform == "win32", "windows_required", "Collector is Windows-only")
        self.kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        self.handle = None
        api = self.kernel
        api.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
        api.OpenProcess.restype = wintypes.HANDLE
        api.CloseHandle.argtypes = (wintypes.HANDLE,)
        api.CloseHandle.restype = wintypes.BOOL
        api.QueryFullProcessImageNameW.argtypes = (wintypes.HANDLE, wintypes.DWORD,
                                                   wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD))
        api.QueryFullProcessImageNameW.restype = wintypes.BOOL
        api.GetProcessTimes.argtypes = (wintypes.HANDLE,) + (ctypes.POINTER(wintypes.FILETIME),) * 4
        api.GetProcessTimes.restype = wintypes.BOOL
        api.GetExitCodeProcess.argtypes = (wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD))
        api.GetExitCodeProcess.restype = wintypes.BOOL
        api.ReadProcessMemory.argtypes = (wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                         ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t))
        api.ReadProcessMemory.restype = wintypes.BOOL
        api.CreateToolhelp32Snapshot.argtypes = (wintypes.DWORD, wintypes.DWORD)
        api.CreateToolhelp32Snapshot.restype = wintypes.HANDLE

        class ModuleEntry(ctypes.Structure):
            _fields_ = [("dwSize", wintypes.DWORD), ("th32ModuleID", wintypes.DWORD),
                        ("th32ProcessID", wintypes.DWORD), ("GlblcntUsage", wintypes.DWORD),
                        ("ProccntUsage", wintypes.DWORD), ("modBaseAddr", ctypes.c_void_p),
                        ("modBaseSize", wintypes.DWORD), ("hModule", wintypes.HMODULE),
                        ("szModule", wintypes.WCHAR * 256), ("szExePath", wintypes.WCHAR * 260)]
        self.ModuleEntry = ModuleEntry
        for name in ("Module32FirstW", "Module32NextW"):
            method = getattr(api, name)
            method.argtypes = (wintypes.HANDLE, ctypes.POINTER(ModuleEntry))
            method.restype = wintypes.BOOL

    @staticmethod
    def failed(code, function):
        return CollectionError(code, f"{function} failed (Win32 error {ctypes.get_last_error()})")

    def open(self, pid, rights):
        require(rights == PROCESS_RIGHTS, "rights_rejected", "Only access rights 0x1010 are permitted")
        self.handle = self.kernel.OpenProcess(PROCESS_RIGHTS, False, pid)
        if not self.handle:
            raise self.failed("open_process_failed", "OpenProcess")

    def close(self):
        if self.handle:
            self.kernel.CloseHandle(self.handle)
            self.handle = None

    def query_image(self):
        text = ctypes.create_unicode_buffer(32768)
        size = wintypes.DWORD(len(text))
        if not self.kernel.QueryFullProcessImageNameW(self.handle, 0, text, ctypes.byref(size)):
            raise self.failed("query_image_failed", "QueryFullProcessImageNameW")
        return text.value

    def process_state(self):
        start, end, kernel, user = (wintypes.FILETIME() for _ in range(4))
        if not self.kernel.GetProcessTimes(self.handle, ctypes.byref(start), ctypes.byref(end),
                                           ctypes.byref(kernel), ctypes.byref(user)):
            raise self.failed("process_times_failed", "GetProcessTimes")
        code = wintypes.DWORD()
        if not self.kernel.GetExitCodeProcess(self.handle, ctypes.byref(code)):
            raise self.failed("exit_status_failed", "GetExitCodeProcess")
        return {"start_filetime": (start.dwHighDateTime << 32) | start.dwLowDateTime,
                "exit_filetime": (end.dwHighDateTime << 32) | end.dwLowDateTime,
                "exit_code": code.value}

    def main_module(self, pid, expected_path):
        snapshot = self.kernel.CreateToolhelp32Snapshot(0x18, pid)  # MODULE | MODULE32
        if snapshot == ctypes.c_void_p(-1).value:
            raise self.failed("module_snapshot_failed", "CreateToolhelp32Snapshot")
        try:
            entry = self.ModuleEntry()
            entry.dwSize = ctypes.sizeof(entry)
            if not self.kernel.Module32FirstW(snapshot, ctypes.byref(entry)):
                raise self.failed("module_snapshot_failed", "Module32FirstW")
            while True:
                # No unrelated module names/paths are retained or reported.
                if entry.szModule.casefold() == GAME_BASENAME:
                    path = canonical_game_file(entry.szExePath)
                    if same_canonical_path(path, expected_path):
                        return {"base": int(entry.modBaseAddr or 0), "size": entry.modBaseSize,
                                "path": str(path)}
                if not self.kernel.Module32NextW(snapshot, ctypes.byref(entry)):
                    error = ctypes.get_last_error()
                    if error != 18:  # ERROR_NO_MORE_FILES
                        raise self.failed("module_snapshot_failed", "Module32NextW")
                    break
            raise CollectionError("main_module_not_found", "Exact selected main game module was not found")
        finally:
            self.kernel.CloseHandle(snapshot)

    def read(self, address, size):
        require(type(size) is int and 0 < size <= HEADER_LIMIT, "read_size_rejected", "Read exceeds fixed bound")
        buffer = ctypes.create_string_buffer(size)
        received = ctypes.c_size_t()
        ok = self.kernel.ReadProcessMemory(self.handle, ctypes.c_void_p(address), buffer, size,
                                            ctypes.byref(received))
        actual = min(received.value, size)
        complete = bool(ok and received.value == size)
        return {"data": bytes(buffer.raw[:actual]), "complete": complete,
                "error": None if complete else f"ReadProcessMemory_error:{ctypes.get_last_error()}"}


def report_base(prepared, pid):
    return {"format": 1, "started_utc": utc_now(), "finished_utc": None, "pid": pid,
            "start_filetime": None, "image_path": str(prepared["image_path"]),
            "game_disk_sha256": prepared["image_sha256"], "manifest_sha256": prepared["manifest_sha256"],
            "process_access": "0x1010", "read_only": True,
            "evidence_kind": "Current bounded read-only observations of the explicitly selected game process.",
            "observer_impact": "Query handle, main-module snapshot, one header read, and two passes over 17 fixed ranges; no pause or target writes.",
            "game_memory_written": False, "game_paused": False, "remote_functions_called": False,
            "live_installation_tested": False, "installation_ready": False,
            "live_protection_verified": False, "identity_validated": False,
            "all_signatures_match": False, "collection_status": "not_started", "errors": [],
            "coverage": {"requested": 17, "read_twice": 0, "stable": 0, "matched": 0, "complete": False},
            "checks": [{"name": name, "rva": rva, "expected_hex": data.hex(),
                        "observed_hex": None, "first_observed_hex": None, "match": False,
                        "stable": False, "status": "not_read"}
                       for name, (rva, data) in prepared["signatures"].items()]}


def verify_running(state, expected_start=None):
    require(type(state.get("start_filetime")) is int and state["start_filetime"] > 0,
            "invalid_start_time", "Process start FILETIME unavailable")
    require(state.get("exit_code") == STILL_ACTIVE and state.get("exit_filetime") == 0,
            "process_exited", "Selected process exited or is no longer confirmed active")
    if expected_start is not None:
        require(state["start_filetime"] == expected_start, "process_identity_changed", "Process start time changed")


def apply_samples(report, signatures, first, second):
    """Pure recomputation; API sample booleans cannot substitute for exact lengths."""
    twice = stable_count = matches = 0
    for row in report["checks"]:
        name = row["name"]
        expected = signatures[name][1]
        a, b = first.get(name), second.get(name)
        complete_a = bool(a and a.get("complete") is True and type(a.get("data")) is bytes and len(a["data"]) == len(expected))
        complete_b = bool(b and b.get("complete") is True and type(b.get("data")) is bytes and len(b["data"]) == len(expected))
        row["first_observed_hex"] = a["data"].hex() if complete_a else None
        row["observed_hex"] = b["data"].hex() if complete_b else None
        row["stable"] = bool(complete_a and complete_b and a["data"] == b["data"])
        row["match"] = bool(row["stable"] and b["data"] == expected)
        row["status"] = "read_failed" if not (complete_a and complete_b) else (
            "unstable" if not row["stable"] else ("match" if row["match"] else "mismatch"))
        row["first_difference"] = offline.first_difference(expected, b["data"]) if complete_b else None
        for label, sample in (("first", a), ("second", b)):
            if sample and (sample.get("complete") is not True or type(sample.get("data")) is not bytes or
                           len(sample.get("data", b"")) != len(expected)):
                row[label + "_read_error"] = sample.get("error") or "invalid_read_result"
                data = sample.get("data", b"")
                if type(data) is bytes:
                    row[label + "_partial_hex"] = data[:len(expected)].hex()
        twice += bool(complete_a and complete_b)
        stable_count += row["stable"]
        matches += row["match"]
    report["coverage"] = {"requested": 17, "read_twice": twice, "stable": stable_count,
                          "matched": matches, "complete": twice == 17}


def collect(prepared, pid, api, delay=time.sleep):
    offline.integer(pid, "explicit PID", 1)
    report = report_base(prepared, pid)
    first, second = {}, {}
    try:
        api.open(pid, PROCESS_RIGHTS)
        process_path = canonical_game_file(api.query_image())
        require(same_canonical_path(process_path, prepared["image_path"]), "process_image_mismatch",
                "QueryFullProcessImageNameW does not match explicitly selected image")
        before = api.process_state()
        report["process_before"] = before
        report["start_filetime"] = before.get("start_filetime")
        verify_running(before)
        module = api.main_module(pid, prepared["image_path"])
        report["game"] = {"name": "DarkSoulsIII.exe", **module}
        base, size = module["base"], module["size"]
        require(type(base) is int and 0 < base < (1 << 64) and type(size) is int and
                HEADER_LIMIT <= size <= offline.UINT32_MAX and base + size < (1 << 64),
                "invalid_module_range", "Main module range is invalid")
        require(size == prepared["manifest"]["image_size"], "module_size_mismatch", "Main module size differs from manifest")
        header = api.read(base, HEADER_LIMIT)
        require(header.get("complete") is True and type(header.get("data")) is bytes and
                len(header["data"]) == HEADER_LIMIT, "header_read_failed", "Cannot read complete bounded loaded header")
        identity = loaded_identity(header["data"])
        report["loaded_header"] = identity
        require(identity["timestamp"] == prepared["manifest"]["timestamp"] and identity["image_size"] == size,
                "loaded_build_identity_mismatch", "Loaded timestamp/image size differ from manifest")
        for name, (rva, expected) in prepared["signatures"].items():
            require(0 <= rva and rva + len(expected) <= size, "fixed_range_invalid", "Fixed manifest range exceeds module")
            first[name] = api.read(base + rva, len(expected))
        delay(SAMPLE_INTERVAL_SECONDS)
        for name, (rva, expected) in prepared["signatures"].items():
            second[name] = api.read(base + rva, len(expected))
        after = api.process_state()
        report["process_after"] = after
        verify_running(after, before["start_filetime"])
        final_path = canonical_game_file(api.query_image())
        require(same_canonical_path(final_path, prepared["image_path"]), "process_image_changed", "Process image path changed")
        report["identity_validated"] = True
        report["collection_status"] = "complete_diagnostics"
    except CollectionError as error:
        report["collection_status"] = "runtime_error"
        report["errors"].append({"code": error.code, "message": str(error)})
    except (OSError, ValueError, KeyError, TypeError, struct.error) as error:
        report["collection_status"] = "runtime_error"
        report["errors"].append({"code": "runtime_input_or_api_error", "message": str(error)})
    finally:
        api.close()
        apply_samples(report, prepared["signatures"], first, second)
        report["all_signatures_match"] = bool(report["identity_validated"] and report["coverage"]["matched"] == 17)
        report["finished_utc"] = utc_now()
    exit_code = 3 if report["errors"] else (0 if report["all_signatures_match"] else 1)
    return report, exit_code


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, required=True)
    for option in ("manifest", "image", "report"):
        parser.add_argument("--" + option, type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        offline.integer(args.pid, "explicit PID", 1)
        validate_report_path(args.report, (args.manifest, args.image))
        prepared = prepare(args.manifest, args.image)
        try:
            api = NativeApi()
        except CollectionError as error:
            report = report_base(prepared, args.pid)
            report["collection_status"] = "runtime_error"
            report["errors"] = [{"code": error.code, "message": str(error)}]
            report["finished_utc"] = utc_now()
            exit_code = 3
        else:
            report, exit_code = collect(prepared, args.pid, api)
        # Exclusive creation protects old evidence even if a new path appears mid-run.
        with args.report.open("x", encoding="utf-8", newline="\n") as stream:
            json.dump(report, stream, ensure_ascii=False, indent=2, allow_nan=False)
            stream.write("\n")
        print("New bounded read-only collection report written; installation and protection remain unverified.")
        return exit_code
    except (CollectionError, offline.AuditError, OSError, UnicodeError, ValueError,
            TypeError, KeyError, RuntimeError, struct.error) as error:
        print(f"Collector input/report error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
