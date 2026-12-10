#!/usr/bin/env python3
"""Read-only, explicit-PID diagnostic snapshots for the declared game build.

This tool never publishes BsDefenseFacts or grants a live binding. Equal reads
do not prove object lifetime, authentication, or absence of ABA reuse.
Exit 0: complete, stable observations; 1: mismatch/partial/change; 2: bad input;
3: runtime identity/API failure. An absent title-screen object is not read failure.
"""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
import time

import collect_game_signatures as signatures

ROOT_NAMES = {"world", "game_data", "session_manager", "identity_singleton"}
OFFSET_NAMES = {
    "world_player", "player_sid", "player_area", "player_modules", "modules_transform",
    "transform_position", "game_player_data", "data_online_id", "data_session_type",
    "manager_session", "session_lobby", "session_begin", "session_end", "singleton_wrapper",
    "wrapper_backing", "backing_identity", "identity_sid", "member_wrapper", "member_owner", "member_sid",
}
MAX_ADDRESS = (1 << 64) - 1


def require(condition, message):
    if not condition:
        raise ValueError(message)


def load_layout(path, prepared):
    raw = signatures.offline.read_bounded(path, 64 * 1024)
    layout = json.loads(raw)
    require(type(layout) is dict and type(layout.get("format")) is int and layout["format"] == 1, "Unsupported state-layout format")
    for name in ("timestamp", "image_size"):
        require(type(layout.get(name)) is int and layout[name] == prepared["manifest"][name],
                "Layout build identity differs from signature manifest")
    digest = layout.get("game_sha256")
    require(type(digest) is str and re.fullmatch(r"[0-9a-f]{64}", digest) and digest == prepared["image_sha256"],
            "Selected game file SHA256 does not match state-layout evidence")
    for group, names, ceiling in (("roots", ROOT_NAMES, layout["image_size"] - 8),
                                  ("offsets", OFFSET_NAMES, 65535)):
        require(type(layout.get(group)) is dict and set(layout[group]) == names, "Unexpected layout fields")
        decoded = {}
        for name, value in layout[group].items():
            require(type(value) is str and re.fullmatch(r"0x[0-9a-fA-F]{1,8}", value), "Invalid named layout integer")
            decoded[name] = int(value, 16)
            require(0 <= decoded[name] <= ceiling, "Layout offset outside fixed bounds")
        layout[group] = decoded
    limits = layout.get("limits")
    require(type(limits) is dict and set(limits) == {"members", "reads_per_sample", "bytes_per_sample"}, "Unexpected limits")
    for name, maximum in (("members", 16), ("reads_per_sample", 192), ("bytes_per_sample", 4096)):
        require(type(limits[name]) is int and 1 <= limits[name] <= maximum, "Layout exceeds observer budget")
    return layout, hashlib.sha256(raw).hexdigest()


class Reader:
    def __init__(self, api, limits):
        self.api, self.limits = api, limits
        self.records, self.errors = [], []
        self.total_bytes = 0

    def value(self, label, address, width):
        row = {"field": label, "address": hex(address), "bytes": width}
        if not 0 < address <= MAX_ADDRESS - width:
            row["status"] = "invalid_address"
        elif (len(self.records) >= self.limits["reads_per_sample"] or
              self.total_bytes + width > self.limits["bytes_per_sample"]):
            row["status"] = "budget_exceeded"
        else:
            result = self.api.read(address, width)
            self.total_bytes += width
            data = result.get("data")
            if result.get("complete") is True and type(data) is bytes and len(data) == width:
                row.update(status="complete", value=int.from_bytes(data, "little"))
            else:
                row.update(status="read_failed", system_error=result.get("system_error", result.get("error")))
        self.records.append(row)
        if row["status"] != "complete":
            self.errors.append({"field": label, "status": row["status"]})
        return row.get("value")


def sample(api, base, layout):
    reader = Reader(api, layout["limits"])
    offsets = layout["offsets"]
    roots = {name: reader.value(name + ".root", base + rva, 8) for name, rva in layout["roots"].items()}
    state = {"roots": roots, "local": {}, "session": {}, "members": []}

    def field(parent, name, label, width=8):
        return reader.value(label, parent + offsets[name], width) if parent else None

    def identity(wrapper, label):
        backing = field(wrapper, "wrapper_backing", label + ".backing")
        obj = field(backing, "backing_identity", label + ".identity")
        return field(obj, "identity_sid", label + ".sid")

    local = state["local"]
    player = field(roots["world"], "world_player", "local.player")
    local["player"] = player
    local["sid"] = field(player, "player_sid", "local.sid", 2)
    local["area_raw"] = field(player, "player_area", "local.area", 4)
    modules = field(player, "player_modules", "local.modules")
    transform = field(modules, "modules_transform", "local.transform")
    position = field(transform, "transform_position", "local.position_bits", 12)
    local["position_bits"] = None if position is None else [hex((position >> (i * 32)) & 0xffffffff) for i in range(3)]
    data = field(roots["game_data"], "game_player_data", "local.player_data")
    local["online_id"] = field(data, "data_online_id", "local.online_id", 4)
    local["session_type"] = field(data, "data_session_type", "local.session_type", 1)
    singleton = roots["identity_singleton"]
    local["steam_id"] = identity(singleton + offsets["singleton_wrapper"], "local.identity") if singleton else None

    session = field(roots["session_manager"], "manager_session", "session.object")
    row = state["session"]
    row["object"] = session
    row["lobby_id"] = field(session, "session_lobby", "session.lobby")
    begin = field(session, "session_begin", "session.begin")
    end = field(session, "session_end", "session.end")
    row.update(begin=begin, end=end, member_count=None, owners=None)
    if begin is not None and end is not None:
        if end < begin or (end - begin) % 8 or (end - begin) // 8 > layout["limits"]["members"] or (end != begin and begin == 0):
            reader.errors.append({"field": "session.members", "status": "invalid_extent"})
        else:
            count = (end - begin) // 8
            row["member_count"] = count
            owners = 0
            owners_complete = True
            for i in range(count):
                label = "member[" + str(i) + "]"
                member = reader.value(label + ".object", begin + i * 8, 8)
                item = {"object": member}
                if member == 0:
                    reader.errors.append({"field": label, "status": "null_member"})
                item["owner_flag"] = field(member, "member_owner", label + ".owner", 1)
                item["reported_sid"] = field(member, "member_sid", label + ".reported_sid")
                item["identity_sid"] = identity(member + offsets["member_wrapper"], label) if member else None
                if item["owner_flag"] is None:
                    owners_complete = False
                elif item["owner_flag"]:
                    owners += 1
                state["members"].append(item)
            row["owners"] = owners if owners_complete else None
    return {"state": state, "reads": reader.records, "errors": reader.errors,
            "read_requests": len(reader.records), "read_bytes": reader.total_bytes}


def observe(prepared, layout, pid, start_filetime, api, delay=time.sleep, expected_game=None):
    report = {"samples": [], "identity_validated": False, "stable_observation": False,
              "all_requested_reads_complete": False, "status": "runtime_error", "errors": []}
    try:
        api.open(pid, signatures.PROCESS_RIGHTS)
        before = api.process_state()
        signatures.verify_running(before, start_filetime)
        path = signatures.canonical_game_file(api.query_image())
        signatures.require(signatures.same_canonical_path(path, prepared["image_path"]), "process_image_mismatch", "Process path changed")
        module = api.main_module(pid, prepared["image_path"])
        signatures.require(module["size"] == layout["image_size"] and
                           0 < module["base"] <= MAX_ADDRESS - layout["image_size"], "invalid_module_range", "Module identity differs")
        signatures.require(expected_game is None or (module["base"] == expected_game["base"] and module["size"] == expected_game["size"]),
                           "module_changed_since_preflight", "Module differs from signature preflight")
        for i in range(2):
            if i:
                delay(signatures.SAMPLE_INTERVAL_SECONDS)
            report["samples"].append(sample(api, module["base"], layout))
        after = api.process_state()
        signatures.verify_running(after, start_filetime)
        final_path = signatures.canonical_game_file(api.query_image())
        final_module = api.main_module(pid, prepared["image_path"])
        signatures.require(signatures.same_canonical_path(final_path, path) and final_module == module,
                           "process_image_changed", "Main module changed during observation")
        report.update(identity_validated=True, process_before=before, process_after=after, game=module)
        first, second = report["samples"]
        report["all_requested_reads_complete"] = not first["errors"] and not second["errors"]
        report["stable_observation"] = first["state"] == second["state"] and first["reads"] == second["reads"]
        report["status"] = "stable_diagnostics" if report["all_requested_reads_complete"] and report["stable_observation"] else "partial_or_changed"
    except (signatures.CollectionError, OSError, ValueError, TypeError, KeyError, OverflowError) as error:
        report["errors"].append({"type": type(error).__name__, "message": str(error)})
    finally:
        api.close()
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, required=True)
    for name in ("manifest", "image", "layout", "report"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        signatures.offline.integer(args.pid, "explicit PID", 1)
        signatures.validate_report_path(args.report, (args.manifest, args.image, args.layout))
        prepared = signatures.prepare(args.manifest, args.image)
        layout, layout_hash = load_layout(args.layout, prepared)
        try:
            preflight, preflight_exit = signatures.collect(prepared, args.pid, signatures.NativeApi())
        except (signatures.CollectionError, OSError) as error:
            preflight, preflight_exit = {"errors": [{"type": type(error).__name__, "message": str(error)}]}, 3
        result = {"status": "preflight_blocked", "samples": []}
        if preflight_exit == 0:
            try:
                result = observe(prepared, layout, args.pid, preflight["start_filetime"], signatures.NativeApi(), expected_game=preflight["game"])
            except (signatures.CollectionError, OSError) as error:
                result = {"status": "runtime_error", "samples": [], "errors": [{"type": type(error).__name__, "message": str(error)}]}
        report = {"format": 1, "finished_utc": datetime.now(timezone.utc).isoformat(),
                  "pid": args.pid, "image_path": str(prepared["image_path"]), "image_sha256": prepared["image_sha256"],
                  "layout_sha256": layout_hash, "signature_preflight": preflight, "observation": result,
                  "read_only": True, "game_memory_written": False, "game_paused": False,
                  "remote_functions_called": False, "lifetime_guaranteed": False, "binding_ready": False,
                  "live_protection_verified": False,
                  "limitations": ["No game-owned lock or retained native object is held.",
                                  "Equal samples cannot establish authentication or exclude ABA reuse.",
                                  "These observations must not be supplied as trusted BsDefenseFacts."]}
        with args.report.open("x", encoding="utf-8") as handle:
            json.dump(report, handle, ensure_ascii=False, indent=2, allow_nan=False)
            handle.write("\n")
        print(json.dumps({"report": str(args.report), "status": result["status"], "binding_ready": False}))
        if result["status"] == "stable_diagnostics":
            return 0
        return 3 if preflight_exit == 3 or result["status"] == "runtime_error" else 1
    except (signatures.CollectionError, signatures.offline.AuditError, OSError, ValueError,
            UnicodeError, TypeError, KeyError, RecursionError, struct.error) as error:
        print("State observer input/runtime error: " + str(error), file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
