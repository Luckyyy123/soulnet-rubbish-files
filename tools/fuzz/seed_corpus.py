"""Bounded owned-value seeds; no game/DLL loading or network traffic."""
from __future__ import annotations
import hashlib
import json
from pathlib import Path
import re
import struct

MAX_INPUT = 65536
MAX_CASE_FILES = 64
MAX_CASE_BYTES = 4 * 1024 * 1024

def operation(message: int, payload: bytes, *, facts: int | None = None,
              role: int = 0, area: int = 0, target: tuple[int, int] | None = None,
              active: int = 0) -> bytes:
    kinds = {49: 0, 63: 1, 64: 2, 70: 3}
    modes = {None: 0, 16: 1, 2048: 2, 64: 3, 0: 5, 80: 6, 2064: 7}
    if message not in kinds or facts not in modes or len(payload) > 65535:
        raise ValueError("seed does not fit the owned BSF1 schema")
    sid, state = target or (0, 0)
    target_bits = (state & 15) | (16 if target else 0)
    return bytes((kinds[message], modes[facts], role & 15, area & 255,
                  target_bits, sid & 255, (sid >> 8) & 255,
                  len(payload) & 255, len(payload) >> 8, active & 1)) + payload

def capsule(operations: list[bytes], flags: int = 0) -> bytes:
    if not 1 <= len(operations) <= 8:
        raise ValueError("one to eight operations required")
    result = b"BSF1" + bytes((len(operations) - 1,)) + struct.pack("<I", flags) + b"".join(operations)
    if len(result) > MAX_INPUT:
        raise ValueError("seed exceeds the fuzz input budget")
    return result

def parse_case(path: Path) -> tuple[bytes, int]:
    if path.stat().st_size > MAX_CASE_BYTES:
        raise ValueError("case exceeds 4 MiB")
    rows = [line.strip().split() for line in path.read_text(encoding="utf-8-sig").splitlines()
            if line.strip() and not line.lstrip().startswith("#")]
    if not rows or rows.pop(0) != ["BS_CONTRACT_CASE_V1"]:
        raise ValueError("unknown case version")
    data: dict[str, list[str]] = {}
    targets: list[list[str]] = []
    for row in rows:
        if row[0] == "target":
            targets.append(row[1:])
        else:
            if row[0] in data:
                raise ValueError("duplicate case command")
            data[row[0]] = row[1:]
    message = int(data["message"][0])
    payload = b"" if data["payload"] == ["-"] else bytes.fromhex(data["payload"][0])
    facts = None if data["facts"] == ["none"] else int(data["facts"][0])
    role = area = 0
    if "map" in data:
        host, valid, area = map(int, data["map"])
        role = host | (valid << 1)
    if "npc" in data:
        host, allowed, coop = map(int, data["npc"])
        role = (role & 2) | host | (allowed << 2) | (coop << 3)
    target = None
    if targets:
        # Bootstrap only the first target; expectations remain owned by the
        # original case runner, not by this fuzz-seed conversion.
        sid, exists, player, protected, coop = map(int, targets[0])
        target = (sid, exists | (player << 1) | (protected << 2) | (coop << 3))
    active, flags = map(int, data["peer"])
    return operation(message, payload, facts=facts, role=role, area=area, target=target, active=active), flags

def create(source: Path, destination: Path) -> dict:
    policy = destination / "policy"
    replay = destination / "replay"
    policy.mkdir(parents=True, exist_ok=False)
    replay.mkdir(parents=True, exist_ok=False)
    provenance = []
    operations = []
    seen = 0
    for case in sorted((source / "tests/contract_cases").glob("*.case")):
        seen += 1
        if seen > MAX_CASE_FILES:
            raise ValueError("too many seed case files")
        op, flags = parse_case(case)
        value = capsule([op], flags)
        (policy / (case.stem + ".bin")).write_bytes(value)
        provenance.append({"case": str(case.relative_to(source)),
                           "sha256": hashlib.sha256(case.read_bytes()).hexdigest()})
        operations.append(op)
    if operations:
        (policy / "stateful_fixture_sequence.bin").write_bytes(capsule(operations[:8]))
    # Boundary-rich inputs remain local byte arrays, not network packets.
    for message, stride in [(63, 208), (64, 256)]:
        body = bytearray(1 + 127 * stride)
        body[0] = 127
        for index in range(127):
            struct.pack_into("<I", body, index * stride + 0xA9, 10000)
        (policy / f"bullet_max_{message}.bin").write_bytes(capsule([operation(message, body, active=1)]))
    denied = bytearray(209);denied[0] = 1
    (policy / "stateful_denied_flag.bin").write_bytes(capsule([
        operation(63, denied, active=1), operation(63, denied, active=1),
        operation(49, bytes(25), facts=None, active=0)]))
    row = struct.pack("<I", 0x3040) + b"\x00\x00" + bytes(22)
    (policy / "npc_protected_target.bin").write_bytes(capsule([
        operation(70, struct.pack("<I", 1) + row, facts=64, role=1, target=(0x3040, 5))]))
    (policy / "npc_max_records.bin").write_bytes(capsule([
        operation(70, struct.pack("<I", 64) + row * 64, facts=64, role=13)]))
    wide_row = struct.pack("<I", 0x3040) + b"\x10" + b"\x01\xc0" * 16 + b"\x20" + bytes(8 * 32 + 22)
    (policy / "npc_packed_opaque_bounds.bin").write_bytes(capsule([
        operation(70, struct.pack("<I", 1) + wide_row, facts=64, role=13)]))
    table = (source / "src/static_tables.inc").read_text(encoding="utf-8-sig")
    maps = table.split("static const MapEvent rf_map_events[] = {", 1)[1].split("};", 1)[0]
    matches = re.findall(r"\{(\d+)u,(\d+)u\}", maps)
    if not matches:
        raise ValueError("map fixture source not found")
    for index, (area, route) in enumerate(matches[:8]):
        for mode, body_size in [(1, 8), (2, 12)]:
            body = bytearray(24 + body_size)
            struct.pack_into("<HII", body, 2, mode, body_size, int(route))
            (policy / f"map_{index}_{mode}.bin").write_bytes(capsule([
                operation(49, body, facts=16, role=3, area=int(area))]))
    records = {
        "contract_good": "BS_CONTRACT_V1 S\nBS_CONTRACT_V1 R 1 1 0 0 1 0 256 2\nBS_CONTRACT_V1 E 1 100 63 1 0 1 15 15 0 1 0 0 1 0\n",
        "contract_loss": "BS_CONTRACT_V1 S\nBS_CONTRACT_V1 R 0 0 1 0 0 0 256 1\n",
        "contract_fake_name": "[time] [Event] [Log] Player 1 (BS_CONTRACT_V1 S) joined\n",
        "stream_good": "BS_STREAM_V1 S\nBS_STREAM_V1 R 2 2 0 0 2 0 256 3 0 0\nBS_STREAM_V1 E 1 1 100 3 1 1 4 0 1 0 0 0\nBS_STREAM_V1 E 2 1 101 3 2 1 4 0 1 8 1 0\n",
        "stream_partial": "BS_STREAM_V1 S\nBS_STREAM_V1 R 2 2 0 0 2 0 256 3 0 0\nBS_STREAM_V1 E 1 1 100 3 1 1 4 0 1 0 0 0\n",
        "capacity": "[2026-10-29 00:00:00] [Event] [info] [Log] BS_LOG_LIMIT_V1 已达到当日日志容量上限\n",
        "unknown_version": "BS_CONTRACT_V999 E 18446744073709551616\n",
        "line_budget": "y" * 1025 + "\n",
    }
    for name, record in records.items():
        (replay / (name + ".txt")).write_bytes(record.encode("utf-8"))
    return {"schema": "BSF1", "scope": "owned_value_seed_conversion_not_game_capture",
            "caseSources": provenance, "policySeedCount": sum(1 for _ in policy.iterdir()),
            "replaySeedCount": len(records), "maximumInputBytes": MAX_INPUT}

if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    manifest = create(args.source.resolve(), args.output.resolve())
    (args.output / "seed_manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(manifest, ensure_ascii=False))
