#!/usr/bin/env python3
"""Bounded, local-only analysis of explicitly supplied Blue Sentinel TXT files."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import threading
from dataclasses import dataclass
from typing import Any, Sequence

MAX_FILES = 16
MAX_FILE_BYTES = 32 * 1024 * 1024
MAX_TOTAL_BYTES = 128 * 1024 * 1024
MAX_INPUTS = 32
MAX_DIRECTORY_ENTRIES = 512
MAX_METADATA_LINE = 1024
MAX_HEADERS = 32
MAX_LABELS = 128
MAX_TOOL_OUTPUT = 65536
MAX_REPORT_BYTES = 65536
MAX_TIMEOUT_SECONDS = 30.0
BLOCK_BYTES = 65536
REPARSE_POINT = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)

OFFICIAL_LINE = re.compile(
    r"^\[(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3})\] "
    r"\[Event\] \[info\] \[Log\] (.*)$"
)
HEADER = "========== 自动测试记录开始 =========="
BUILD = re.compile(r"^构建标识：(.{1,128})$")
DLL_HASH = re.compile(r"^【DLL文件指纹】SHA256=([0-9a-fA-F]{64})(?:（[^\r\n]*）)?。?$")
SUMMARY_SECTIONS = (
    "运行摘要", "防护累计", "重组调用观察", "重组记录完整性", "消息合同记录",
    "收包诊断完整性", "复制狗观察",
)
DECISIONS = ("ALLOW", "DROP", "MODIFY", "UNCOVERED", "ERROR")
REASONS_V1 = (
    "none", "allowed", "invalid_buffer", "invalid_facts", "bad_length", "bad_marker",
    "bad_declared_length", "blocked_event", "missing_map", "non_host", "invalid_map",
    "map_route_unknown", "map_mode_mismatch", "bullet_count_mismatch", "denied_bullet",
    "npc_structure_invalid", "missing_npc_role", "missing_npc_targets", "protected_npc",
)
STATUSES = {"complete", "incomplete", "diagnostic_violation", "budget_exhausted"}
SCOPES = {
    "contract": "provided_contract_diagnostic_records_only",
    "stream": "provided_diagnostic_records_only",
}
SAMPLING_FIELDS = ("observed", "omitted", "normal_published", "priority_published",
                   "priority_seen", "sampler_busy", "journal_failed", "reserved")
RECEIVE_FILE_FIELDS = ("full", "busy", "pending", "file_critical_lost", "file_routine_omitted",
                       "file_write_failed", "file_critical_pending")
FILE_FIELDS = ("debugger_output", "trace_seen", "trace_queued", "trace_full", "trace_busy", "trace_truncated",
               "pending", "file_busy", "file_open", "file_size", "file_capacity", "file_write",
               "file_exception", "file_tail", "last_error")


def keyed_diagnostic_record(body: str, tag: str, fields: Sequence[str]) -> dict[str, int] | None:
    words = body.split(" | ", 1)[0].split()
    if len(words) != len(fields) + 1 or words[0] != tag:
        return None
    result: dict[str, int] = {}
    for word in words[1:]:
        key, separator, value = word.partition("=")
        if not separator or key not in fields or key in result or not re.fullmatch(r"[0-9]{1,20}", value):
            return None
        number = int(value)
        if number > (1 << 64) - 1:
            return None
        result[key] = number
    return result


def sampling_record(body: str) -> dict[str, Any] | None:
    words = body.split()
    if len(words) != 27 or words[:2] != ["BS_DIAGNOSTIC_SAMPLING_V1", "R"]:
        return None
    if any(not re.fullmatch(r"[0-9]{1,20}", value) for value in words[2:]):
        return None
    values = [int(value) for value in words[2:]]
    if values[0] > 7 or any(value > (1 << 64) - 1 for value in values):
        return None
    result: dict[str, Any] = {"enabled_mask": values[0]}
    for index, name in enumerate(("receive", "contract", "stream")):
        row = dict(zip(SAMPLING_FIELDS, values[1 + index * 8:1 + (index + 1) * 8]))
        if row["reserved"]:
            return None
        row["unit"] = "calls" if name == "stream" else "events"
        result[name] = row
    return result


class AnalysisError(Exception):
    """An input, path or hard-budget failure; no source file is modified."""


@dataclass(frozen=True)
class Limits:
    max_files: int = MAX_FILES
    max_file_bytes: int = MAX_FILE_BYTES
    max_total_bytes: int = MAX_TOTAL_BYTES
    timeout_seconds: float = 15.0

    def validate(self) -> None:
        for name, value, ceiling in (
            ("max_files", self.max_files, MAX_FILES),
            ("max_file_bytes", self.max_file_bytes, MAX_FILE_BYTES),
            ("max_total_bytes", self.max_total_bytes, MAX_TOTAL_BYTES),
        ):
            if type(value) is not int or not 1 <= value <= ceiling:
                raise AnalysisError(f"{name} must be between 1 and {ceiling}")
        if not 0.05 <= self.timeout_seconds <= MAX_TIMEOUT_SECONDS:
            raise AnalysisError(f"timeout must be between 0.05 and {MAX_TIMEOUT_SECONDS} seconds")


def absolute(path: str | Path) -> Path:
    return Path(os.path.abspath(os.fspath(path)))


def path_key(path: Path) -> str:
    return os.path.normcase(str(absolute(path)))


def overlaps(first: Path, second: Path) -> bool:
    a, b = path_key(first), path_key(second)
    try:
        common = os.path.commonpath((a, b))
    except ValueError:
        return False  # Different Windows volumes.
    return common == a or common == b


def regular_path(path: Path, *, directory: bool = False, missing_leaf: bool = False) -> Path:
    """Reject symlinks/junctions on every existing component before use."""
    path = absolute(path)
    chain = list(reversed(path.parents)) + [path]
    for component in chain:
        try:
            info = component.lstat()
        except FileNotFoundError:
            if missing_leaf and component == path:
                break
            raise AnalysisError(f"Path does not exist: {component}") from None
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & REPARSE_POINT:
            raise AnalysisError(f"Linked/reparse path is not accepted: {component}")
        if component != path and not stat.S_ISDIR(info.st_mode):
            raise AnalysisError(f"Parent is not a directory: {component}")
    if path.exists():
        info = path.lstat()
        wanted = stat.S_ISDIR if directory else stat.S_ISREG
        if not wanted(info.st_mode):
            raise AnalysisError(f"Expected {'directory' if directory else 'regular file'}: {path}")
    elif not missing_leaf:
        raise AnalysisError(f"Path does not exist: {path}")
    return path


def discover(inputs: Sequence[str | Path], limits: Limits) -> tuple[list[Path], list[str], list[Path]]:
    limits.validate()
    if not 1 <= len(inputs) <= MAX_INPUTS:
        raise AnalysisError(f"Supply between 1 and {MAX_INPUTS} explicit --input paths")
    found: list[Path] = []
    seen: set[str] = set()
    warnings: list[str] = []
    roots: list[Path] = []
    for raw in inputs:
        source = absolute(raw)
        try:
            mode = source.lstat().st_mode
        except OSError as error:
            raise AnalysisError(f"Cannot inspect input {source}: {error}") from None
        is_directory = stat.S_ISDIR(mode)
        regular_path(source, directory=is_directory)
        roots.append(source)
        if is_directory:
            selected: list[Path] = []
            with os.scandir(source) as entries:
                for ordinal, entry in enumerate(entries, 1):
                    if ordinal > MAX_DIRECTORY_ENTRIES:
                        raise AnalysisError(f"Directory scan exceeds {MAX_DIRECTORY_ENTRIES} entries: {source}")
                    if Path(entry.name).suffix.lower() != ".txt":
                        continue
                    candidate = regular_path(Path(entry.path))
                    selected.append(candidate)
            candidates = sorted(selected, key=path_key)
        else:
            if source.suffix.lower() != ".txt":
                raise AnalysisError(f"Only explicitly supplied TXT logs are accepted: {source}")
            candidates = [source]
        for candidate in candidates:
            key = path_key(candidate)
            if key in seen:
                warnings.append(f"duplicate_input_ignored:{candidate}")
                continue
            seen.add(key)
            found.append(candidate)
            if len(found) > limits.max_files:
                raise AnalysisError(f"Input count exceeds {limits.max_files}; split the batch")
    if not found:
        raise AnalysisError("No top-level TXT logs were supplied")
    total = 0
    for path in found:
        size = path.stat().st_size
        if size > limits.max_file_bytes:
            raise AnalysisError(f"File exceeds {limits.max_file_bytes} bytes: {path}")
        total += size
        if total > limits.max_total_bytes:
            raise AnalysisError(f"Batch exceeds {limits.max_total_bytes} bytes; split the batch")
    return found, warnings, roots


def snapshot(source: Path, destination: Path, byte_limit: int) -> dict[str, Any]:
    regular_path(source)
    before = source.stat()
    if before.st_size > byte_limit:
        raise AnalysisError(f"Source grew past its byte budget: {source}")
    digest = hashlib.sha256()
    copied = 0
    changed = False
    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0)
    descriptor = os.open(source, flags)
    try:
        opened = os.fstat(descriptor)
        if not stat.S_ISREG(opened.st_mode) or getattr(opened, "st_file_attributes", 0) & REPARSE_POINT:
            raise AnalysisError(f"Source is not a regular unlinked file: {source}")
        if (before.st_dev, before.st_ino) != (opened.st_dev, opened.st_ino):
            raise AnalysisError(f"Source was replaced before capture: {source}")
        with os.fdopen(descriptor, "rb", closefd=False) as input_file, destination.open("xb") as output:
            remaining = before.st_size
            while remaining:
                data = input_file.read(min(BLOCK_BYTES, remaining))
                if not data:
                    changed = True
                    break
                output.write(data)
                digest.update(data)
                copied += len(data)
                remaining -= len(data)
            if input_file.read(1):
                changed = True
            after = os.fstat(descriptor)
            changed |= (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns)
    finally:
        os.close(descriptor)
    return {"sha256": digest.hexdigest(), "captured_bytes": copied,
            "source_bytes_before": before.st_size, "source_changed_during_capture": bool(changed)}


def official_body(line: str) -> tuple[str, str] | None:
    match = OFFICIAL_LINE.fullmatch(line)
    return (match.group(1), match.group(2)) if match else None


def metadata(path: Path) -> dict[str, Any]:
    builds: set[str] = set()
    dlls: set[str] = set()
    chunks: list[dict[str, Any]] = []
    latest: dict[str, dict[str, str]] = {}
    current: dict[str, Any] | None = None
    result: dict[str, Any] = {
        "test_header_count": 0, "stream_start_markers": 0, "contract_start_markers": 0,
        "lobby_notification_records": 0, "first_timestamp": None, "last_timestamp": None,
        "capacity_marker_seen": False, "invalid_utf8_lines": 0, "oversized_metadata_lines": 0,
        "metadata_retention_exhausted": False,
        "sampling_records": 0, "invalid_sampling_records": 0,
        "sampling_enabled": False, "sampling_observation_loss": False,
        "latest_sampling": None,
        "diagnostic_counters_saturated": False, "file_diagnostic_records": 0,
        "file_observation_loss": False, "invalid_file_diagnostic_records": 0,
        "latest_receive_file": None, "latest_file_diagnostic": None,
    }

    def consume(raw: bytes) -> None:
        nonlocal current
        try:
            line = raw.decode("utf-8-sig").rstrip("\r\n")
        except UnicodeDecodeError:
            result["invalid_utf8_lines"] += 1
            return
        parsed = official_body(line)
        if not parsed:
            # Bare machine records are allowed in owned fixtures. Human headers
            # and metadata still require the exact production logger prefix.
            if line == "BS_STREAM_V1 S":
                result["stream_start_markers"] += 1
            elif line == "BS_CONTRACT_V1 S":
                result["contract_start_markers"] += 1
            elif line == "BS_LOG_LIMIT_V1" or line.startswith(("BS_LOG_LIMIT_V1 ", "BS_LOG_LIMIT_V1\t")):
                result["capacity_marker_seen"] = True
            return
        stamp, body = parsed
        if body.startswith("BS_DIAGNOSTIC_SAMPLING_V1"):
            sampled = sampling_record(body)
            if sampled is None:
                result["invalid_sampling_records"] += 1
            else:
                result["sampling_records"] += 1
                result["diagnostic_counters_saturated"] |= any(sampled[key][field] == (1 << 64) - 1
                    for key in ("receive", "contract", "stream") for field in SAMPLING_FIELDS[:-1])
                result["sampling_enabled"] |= sampled["enabled_mask"] != 0
                result["sampling_observation_loss"] |= any(sampled[key]["sampler_busy"] or sampled[key]["journal_failed"]
                                                            for key in ("receive", "contract", "stream"))
                sampled["timestamp"] = stamp
                result["latest_sampling"] = sampled
                if current is not None:
                    current["latest_sampling"] = sampled
        for tag, fields, destination, loss_fields in (
            ("BS_RECEIVE_DIAGNOSTIC_LOSS_V1", RECEIVE_FILE_FIELDS, "latest_receive_file",
             ("full", "busy", "file_critical_lost", "file_write_failed")),
            ("BS_DIAGNOSTIC_FILE_V1", FILE_FIELDS, "latest_file_diagnostic",
             ("trace_full", "trace_busy", "trace_truncated", "file_busy", "file_open", "file_size", "file_capacity", "file_write", "file_exception", "file_tail")),
        ):
            if not body.startswith(tag):
                continue
            file_record = keyed_diagnostic_record(body, tag, fields)
            if file_record is None:
                result["invalid_file_diagnostic_records"] += 1
            else:
                result["file_diagnostic_records"] += 1
                result["file_observation_loss"] |= any(file_record[name] != 0 for name in loss_fields)
                result["diagnostic_counters_saturated"] |= any(value == (1 << 64) - 1 for value in file_record.values())
                result[destination] = {"timestamp": stamp, "values": file_record}
        if result["first_timestamp"] is None:
            result["first_timestamp"] = stamp
        result["last_timestamp"] = stamp
        if body == HEADER:
            result["test_header_count"] += 1
            if len(chunks) < MAX_HEADERS:
                current = {"header_ordinal": result["test_header_count"], "timestamp": stamp,
                           "build_id": None, "dll_sha256": [], "latest_summaries": {}}
                chunks.append(current)
            else:
                current = None
                result["metadata_retention_exhausted"] = True
        found = BUILD.fullmatch(body)
        if found:
            value = found.group(1)
            if len(builds) < MAX_LABELS or value in builds:
                builds.add(value)
            else:
                result["metadata_retention_exhausted"] = True
            if current is not None:
                current["build_id"] = value
        found = DLL_HASH.fullmatch(body)
        if found:
            value = found.group(1).lower()
            if len(dlls) < MAX_LABELS or value in dlls:
                dlls.add(value)
            else:
                result["metadata_retention_exhausted"] = True
            if current is not None and value not in current["dll_sha256"]:
                if len(current["dll_sha256"]) < MAX_LABELS:
                    current["dll_sha256"].append(value)
                else:
                    result["metadata_retention_exhausted"] = True
        for section in SUMMARY_SECTIONS:
            if body.startswith("【" + section + "】"):
                value = {"timestamp": stamp, "text": body[:MAX_METADATA_LINE]}
                latest[section] = value
                if current is not None:
                    current["latest_summaries"][section] = value
                break
        if body == "BS_STREAM_V1 S":
            result["stream_start_markers"] += 1
        elif body == "BS_CONTRACT_V1 S":
            result["contract_start_markers"] += 1
        elif body == "BS_LOG_LIMIT_V1" or body.startswith(("BS_LOG_LIMIT_V1 ", "BS_LOG_LIMIT_V1\t")):
            result["capacity_marker_seen"] = True
        elif body == "New lobby session accepted; session notification requested.":
            result["lobby_notification_records"] += 1

    pending = bytearray()
    discarding = False
    with path.open("rb") as file:
        while data := file.read(BLOCK_BYTES):
            for fragment in data.splitlines(keepends=True):
                end = fragment.endswith(b"\n") or fragment.endswith(b"\r")
                if not discarding:
                    if len(pending) + len(fragment) <= MAX_METADATA_LINE:
                        pending.extend(fragment)
                    else:
                        pending.clear()
                        discarding = True
                        result["oversized_metadata_lines"] += 1
                if end:
                    if not discarding:
                        consume(bytes(pending))
                    pending.clear()
                    discarding = False
    if pending and not discarding:
        consume(bytes(pending))
    result.update({"build_ids": sorted(builds), "dll_sha256": sorted(dlls),
                   "header_segments": chunks, "latest_summaries": latest})
    return result


def run_bounded_process(command: Sequence[str], timeout: float) -> dict[str, Any]:
    """Drain both pipes without retaining or writing unbounded child output."""
    process = subprocess.Popen(list(command), stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, shell=False)
    buffers = {"stdout": bytearray(), "stderr": bytearray()}
    overflow = threading.Event()

    def drain(name: str, pipe: Any) -> None:
        try:
            while data := pipe.read(4096):
                available = MAX_TOOL_OUTPUT - len(buffers[name])
                buffers[name].extend(data[:available])
                if len(data) > available:
                    overflow.set()
                    try:
                        process.kill()
                    except OSError:
                        pass
                    break
        finally:
            pipe.close()

    readers = [threading.Thread(target=drain, args=(name, getattr(process, name)), daemon=True)
               for name in buffers]
    for reader in readers:
        reader.start()
    timed_out = False
    try:
        process.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        timed_out = True
        process.kill()
        process.wait(timeout=5)
    for reader in readers:
        reader.join(timeout=5)
    if any(reader.is_alive() for reader in readers):
        raise AnalysisError("Replay output pipes did not close within the process budget")
    return {"status": "timeout" if timed_out else "output_budget" if overflow.is_set() else "exited",
            "exit_code": process.returncode,
            "stdout": bytes(buffers["stdout"]), "stderr": bytes(buffers["stderr"])}


def _unique_object(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("duplicate JSON key")
        result[key] = value
    return result


def strict_json(raw: bytes) -> Any:
    return json.loads(raw.decode("utf-8-sig"), object_pairs_hook=_unique_object,
                      parse_constant=lambda value: (_ for _ in ()).throw(ValueError("non-finite JSON")))


def run_replay(kind: str, executable: Path, log: Path, folder: Path, limits: Limits) -> dict[str, Any]:
    destination = folder / (kind + ".json")
    command = [str(executable)] + (["--log"] if kind == "contract" else []) + [str(log), str(destination)]
    try:
        execution = run_bounded_process(command, limits.timeout_seconds)
    except (OSError, AnalysisError) as error:
        return {"execution_status": "launch_error", "error": str(error)[:2048], "report": None}
    for stream in ("stdout", "stderr"):
        (folder / (kind + "." + stream + ".txt")).write_bytes(execution[stream])
    result: dict[str, Any] = {"execution_status": execution["status"],
                              "exit_code": execution["exit_code"], "report": None}
    if execution["status"] != "exited":
        return result
    try:
        regular_path(destination)
        if destination.stat().st_size > MAX_REPORT_BYTES:
            raise ValueError("report exceeds JSON budget")
        with destination.open("rb") as report_file:
            raw = report_file.read(MAX_REPORT_BYTES + 1)
        if len(raw) > MAX_REPORT_BYTES:
            raise ValueError("report grew past JSON budget")
        value = strict_json(raw)
        if not isinstance(value, dict) or value.get("scope") != SCOPES[kind] or value.get("status") not in STATUSES:
            raise ValueError("unexpected report scope or status")
        wanted_exit = 0 if value["status"] in {"complete", "incomplete"} else 1
        if execution["exit_code"] != wanted_exit:
            raise ValueError("exit code disagrees with report status")
        for key in ("events", "reports", "runs", "incomplete_signals", "diagnostic_violations", "syntax_errors", "missing_events"):
            if type(value.get(key)) is not int or not 0 <= value[key] <= (1 << 64) - 1:
                raise ValueError("invalid report counter: " + key)
        if kind == "contract":
            for key, count in (("decisions", len(DECISIONS)), ("reasons", len(REASONS_V1))):
                array = value.get(key)
                if not isinstance(array, list) or len(array) != count or any(type(x) is not int or not 0 <= x < 1 << 64 for x in array):
                    raise ValueError("invalid contract count array: " + key)
        result["execution_status"] = "ok"
        result["report"] = value
    except (AnalysisError, OSError, ValueError, UnicodeError, RecursionError) as error:
        result["execution_status"] = "invalid_report"
        result["error"] = str(error)[:2048]
    return result


def display(value: str) -> str:
    # Input filenames and metadata are data, not Markdown/HTML instructions.
    value = " ".join(value.split())
    for old, new in (("&", "&amp;"), ("<", "&lt;"), (">", "&gt;")):
        value = value.replace(old, new)
    return re.sub(r"([\\`*_{}\[\]()#+.!|>~-])", r"\\\1", value[:512])


def render(summary: dict[str, Any]) -> str:
    lines = ["# rf 测试日志汇总", "",
             "本报告只分析显式提供的TXT快照；原文件未修改。元数据来自日志正文，不是签名验证。",
             "complete仅表示所给诊断记录内部完整；未覆盖、缺事实或记录损失不能用于判定玩家作弊。",
             "未运行游戏、加载生产DLL、执行CT或发送网络数据。", "",
             f"文件数：{len(summary['files'])}；归档字节：{summary['captured_bytes']}；构建标识种类：{len(summary['build_ids'])}；DLL指纹种类：{len(summary['dll_sha256'])}。", "",
             "| 编号 | 源文件 | 合同回放 | 流式回放 | 待查记录 |", "| --- | --- | --- | --- | --- |"]
    if summary["mixed_builds"]:
        lines[7:7] = ["本批次含不同构建标识或DLL文件指纹，需分别核对版本。", ""]
    for entry in summary["files"]:
        statuses = []
        for kind in ("contract", "stream"):
            replay = entry["replay"][kind]
            statuses.append(replay["report"]["status"] if replay["execution_status"] == "ok" else replay["execution_status"])
        if entry["metadata"]["sampling_enabled"]:
            statuses = [status + " (sampled)" for status in statuses]
        lines.append(f"| {entry['ordinal']} | {display(entry['source_name'])} | {statuses[0]} | {statuses[1]} | {display('；'.join(entry['notes'])) or '无额外标记'} |")
    for entry in summary["files"]:
        meta = entry["metadata"]
        lines += ["", f"## {entry['ordinal']}. {display(entry['source_name'])}", "",
                  f"归档副本：`{entry['archive_relative']}`；SHA256：`{entry['sha256']}`。",
                  f"首条／末条正式记录时间：{display(meta['first_timestamp'] or '未提取到')} ／ {display(meta['last_timestamp'] or '未提取到')}。",
                  f"构建标识：{display('、'.join(meta['build_ids'])) or '缺失'}；DLL SHA256：{display('、'.join(meta['dll_sha256'])) or '缺失'}。",
                  f"测试单头：{meta['test_header_count']}；stream起点：{meta['stream_start_markers']}；contract起点：{meta['contract_start_markers']}。这些不是已证实的真实联机会话数。"]
        contract = entry["replay"]["contract"]
        if meta["sampling_enabled"]:
            lines += ["", "已启用诊断采样：complete仅表示保留样本内部一致，不代表全部原生调用或封包。omitted为主动省略普通细节；sampler_busy/journal_failed是观察损失。"]
        if meta["diagnostic_counters_saturated"]:
            lines += ["", "存在诊断计数饱和标记；UINT64_MAX不作为真实次数，相关精度不可用。"]
        if meta["file_observation_loss"]:
            lines += ["", "记录到文件写入、队列或早期诊断损失；不能将回放完整性扩展到未落盘部分。"]
        if meta["latest_sampling"]:
            sample = meta["latest_sampling"]
            for name in ("receive", "contract", "stream"):
                row = sample[name]
                def count(field: str) -> str:
                    return "不可计数(饱和)" if row[field] == (1 << 64) - 1 else str(row[field])
                lines.append(f"- {name} ({row['unit']})：观察={count('observed')}；主动省略={count('omitted')}；普通保留={count('normal_published')}；关键保留={count('priority_published')}；采样竞争={count('sampler_busy')}；队列失败={count('journal_failed')}。")
        if contract["execution_status"] == "ok":
            data = contract["report"]
            decisions = "；".join(f"{name}={count}" for name, count in zip(DECISIONS, data["decisions"]))
            reasons = "；".join(f"{name}={count}" for name, count in zip(REASONS_V1, data["reasons"]) if count)
            lines += ["", "合同诊断记录分布（不是独立封包或玩家数量）：", decisions + "。", (reasons or "无可统计的原因记录") + "。"]
        if meta["latest_summaries"]:
            lines += ["", "最后保留的累计摘要（不同段/不同运行的计数不相加）："]
            for value in meta["latest_summaries"].values():
                lines.append("- " + display(value["timestamp"] + " " + value["text"]))
    lines += ["", "## 后续处理", "", "先核对构建/指纹和记录完整性，再按具体问题补自有回归用例。日志缺少包正文与原生对象事实时，不据此宣布已复现或防护完整。", ""]
    return "\n".join(lines)


def analyze(inputs: Sequence[str | Path], output: str | Path, contract_replay: str | Path,
            stream_replay: str | Path, limits: Limits = Limits()) -> dict[str, Any]:
    files, warnings, input_roots = discover(inputs, limits)
    tools = {"contract": regular_path(Path(contract_replay)), "stream": regular_path(Path(stream_replay))}
    target = regular_path(absolute(output), directory=True, missing_leaf=True)
    if target.exists():
        raise AnalysisError("Output must be a new directory; existing reports are not overwritten")
    if any(overlaps(target, root) for root in input_roots):
        raise AnalysisError("Output directory must not overlap an explicit input path")
    if any(overlaps(target, tool) for tool in tools.values()):
        raise AnalysisError("Output directory must not overlap a replay executable")
    target.mkdir()
    (target / "originals").mkdir()
    (target / "diagnostics").mkdir()
    summary: dict[str, Any] = {"format": "BS_TEST_LOG_ANALYSIS_V1", "scope": "explicit_local_txt_snapshots_only",
                              "analysis_status": "running", "source_files_modified": False,
                              "game_accessed": False, "network_sent": False,
                              "replay_executables": {kind: str(executable) for kind, executable in tools.items()},
                              "limits": {"max_files": limits.max_files, "max_file_bytes": limits.max_file_bytes,
                                         "max_total_bytes": limits.max_total_bytes,
                                         "timeout_seconds_per_replay": limits.timeout_seconds},
                              "captured_bytes": 0, "warnings": warnings, "files": []}
    try:
        for ordinal, source in enumerate(files, 1):
            temporary = target / "originals" / f"{ordinal:03d}_capturing.txt"
            capture = snapshot(source, temporary, min(limits.max_file_bytes, limits.max_total_bytes - summary["captured_bytes"]))
            archive = temporary.with_name(f"{ordinal:03d}_{capture['sha256']}.txt")
            temporary.rename(archive)
            summary["captured_bytes"] += capture["captured_bytes"]
            folder = target / "diagnostics" / f"{ordinal:03d}_{capture['sha256'][:16]}"
            folder.mkdir()
            meta = metadata(archive)
            replays = {kind: run_replay(kind, executable, archive, folder, limits) for kind, executable in tools.items()}
            notes = []
            if meta["sampling_enabled"]:
                notes.append("诊断采样已启用，回放只覆盖保留样本")
            if meta["sampling_observation_loss"]:
                notes.append("采样器竞争或诊断队列丢失")
            if meta["invalid_sampling_records"]:
                notes.append("采样摘要格式错误，不能据此判断覆盖率")
            if meta["diagnostic_counters_saturated"]:
                notes.append("诊断计数饱和，部分次数精度不可用")
            if meta["file_observation_loss"]:
                notes.append("文件或早期诊断记录存在损失")
            if meta["invalid_file_diagnostic_records"]:
                notes.append("文件诊断摘要格式错误")
            if not meta["test_header_count"]:
                notes.append("缺自动测试单头")
            if capture["source_changed_during_capture"]:
                notes.append("读取时源文件变化，归档只代表已读取快照")
            if not meta["build_ids"]:
                notes.append("缺构建标识")
            if not meta["dll_sha256"]:
                notes.append("缺DLL文件指纹")
            if meta["test_header_count"] > 1:
                notes.append("含多个测试单头；可能来自重开、跨日或表头重试")
            if len(meta["build_ids"]) > 1 or len(meta["dll_sha256"]) > 1:
                notes.append("同文件含多个版本标识")
            if meta["capacity_marker_seen"]:
                notes.append("出现当日日志容量标记")
            if meta["metadata_retention_exhausted"] or meta["oversized_metadata_lines"] or meta["invalid_utf8_lines"]:
                notes.append("元数据提取不完整")
            for kind, replay in replays.items():
                if replay["execution_status"] != "ok":
                    notes.append(kind + "回放工具未产生可用报告")
                elif replay["report"]["status"] != "complete":
                    notes.append(kind + ":" + replay["report"]["status"] + "/" + str(replay["report"].get("first_issue", "unknown"))[:128])
            summary["files"].append({"ordinal": ordinal, "source": str(source), "source_name": source.name,
                                      "archive_relative": archive.relative_to(target).as_posix(), **capture,
                                      "metadata": meta, "replay": replays, "notes": notes})
        summary["build_ids"] = sorted({value for entry in summary["files"] for value in entry["metadata"]["build_ids"]})
        summary["dll_sha256"] = sorted({value for entry in summary["files"] for value in entry["metadata"]["dll_sha256"]})
        summary["mixed_builds"] = len(summary["build_ids"]) > 1 or len(summary["dll_sha256"]) > 1
        if summary["mixed_builds"]:
            summary["warnings"].append("batch_contains_multiple_build_or_file_identities")
        summary["analysis_status"] = "completed_with_tool_errors" if any(
            replay["execution_status"] != "ok" for entry in summary["files"] for replay in entry["replay"].values()
        ) else "completed"
        (target / "汇总.md").write_text(render(summary), encoding="utf-8")
    except Exception as error:
        summary["analysis_status"] = "failed"
        summary["error"] = str(error)[:2048]
        raise
    finally:
        (target / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return summary


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Local-only bounded batch analysis; testers do not need to run this tool.")
    parser.add_argument("--input", action="append", required=True, help="Explicit TXT or top-level directory; repeat for multiple testers")
    parser.add_argument("--output", required=True, help="New report directory, outside all explicit input directories")
    parser.add_argument("--contract-replay", required=True, help="Trusted compiled contract replay executable")
    parser.add_argument("--stream-replay", required=True, help="Trusted compiled stream replay executable")
    parser.add_argument("--max-files", type=int, default=MAX_FILES)
    parser.add_argument("--max-file-bytes", type=int, default=MAX_FILE_BYTES)
    parser.add_argument("--max-total-bytes", type=int, default=MAX_TOTAL_BYTES)
    parser.add_argument("--timeout-seconds", type=float, default=15.0)
    args = parser.parse_args(argv)
    try:
        result = analyze(args.input, args.output, args.contract_replay, args.stream_replay,
                         Limits(args.max_files, args.max_file_bytes, args.max_total_bytes, args.timeout_seconds))
        print(json.dumps({"status": result["analysis_status"], "files": len(result["files"]), "output": str(absolute(args.output))}, ensure_ascii=False))
        return 0 if result["analysis_status"] == "completed" else 1
    except (AnalysisError, OSError, ValueError, RecursionError) as error:
        print("Analysis failed: " + str(error), file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
