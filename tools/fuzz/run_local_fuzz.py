"""Run verified local libFuzzer/ASan targets with hard process/log budgets."""
from __future__ import annotations
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import threading
import uuid
from seed_corpus import create

MAX_RUNS = 200000
MAX_SECONDS = 45
MAX_LOG_BYTES = 4 * 1024 * 1024
MAX_RUN_FILES = 4096
MAX_RUN_BYTES = 64 * 1024 * 1024
TARGETS = {"policy": "rf_policy_fuzzer.exe", "replay": "rf_replay_fuzzer.exe"}

def digest(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as source:
        for data in iter(lambda: source.read(65536), b""):
            result.update(data)
    return result.hexdigest()

def frozen_artifacts(source: Path) -> dict[str, str]:
    candidates = [source.parent / branch / "Release" / name
                  for branch in ("自用", "rf") for name in ("dinput8.dll", "Release.7z")]
    return {str(path): digest(path) for path in candidates if path.is_file()}

def execute(arguments: list[str], log: Path, timeout: int, environment: dict[str, str], budget_root: Path) -> dict:
    status = {"logBudgetExceeded": False, "logBytes": 0, "readerError": None, "timeout": False,
              "fileBudgetExceeded": False, "observedRunFiles": 0, "observedRunBytes": 0}
    process = subprocess.Popen(arguments, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, env=environment, shell=False,
                               creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
    def capture() -> None:
        try:
            with log.open("xb") as output:
                while True:
                    block = process.stdout.read(65536)
                    if not block:
                        break
                    remaining = MAX_LOG_BYTES - status["logBytes"]
                    output.write(block[:remaining])
                    status["logBytes"] += min(len(block), remaining)
                    if len(block) > remaining:
                        status["logBudgetExceeded"] = True
                        process.kill()
        except (OSError, ValueError) as error:
            status["readerError"] = str(error)
            if process.poll() is None:
                process.kill()
    reader = threading.Thread(target=capture, daemon=True)
    monitor_done = threading.Event()
    def monitor_files() -> None:
        while not monitor_done.is_set():
            count = total = 0
            for directory, _, names in os.walk(budget_root):
                for name in names:
                    try:
                        total += (Path(directory) / name).stat().st_size
                    except FileNotFoundError:
                        continue
                    count += 1
                    if count > MAX_RUN_FILES or total > MAX_RUN_BYTES:
                        break
                if count > MAX_RUN_FILES or total > MAX_RUN_BYTES:
                    break
            status["observedRunFiles"] = max(count, status["observedRunFiles"])
            status["observedRunBytes"] = max(total, status["observedRunBytes"])
            if count > MAX_RUN_FILES or total > MAX_RUN_BYTES:
                status["fileBudgetExceeded"] = True
                if process.poll() is None:
                    process.kill()
                break
            monitor_done.wait(0.1)
    monitor = threading.Thread(target=monitor_files, daemon=True)
    reader.start()
    monitor.start()
    try:
        process.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        status["timeout"] = True
        process.kill()
        process.wait(timeout=5)
    monitor_done.set()
    monitor.join(timeout=2)
    reader.join(timeout=3)
    if reader.is_alive():
        status["readerError"] = "reader did not finish after child exit"
        process.stdout.close()
        reader.join(timeout=1)
    process.stdout.close()
    status["exitCode"] = process.returncode
    status["arguments"] = arguments
    text = log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
    completed = re.findall(r"#(\d+)\s+DONE", text)
    status["completedRuns"] = int(completed[-1]) if completed else None
    counters = re.findall(r"\(([\d,]+) inline 8-bit counters\)", text)
    status["instrumentedCounters"] = int(counters[-1].replace(",", "")) if counters else None
    # MSVC's counter instrumentation can report ft without a cov field.
    coverage = re.findall(r"\bcov: ([\d,]+)", text)
    features = re.findall(r"\bft: ([\d,]+)", text)
    status["coveredEdges"] = int(coverage[-1].replace(",", "")) if coverage else None
    status["features"] = int(features[-1].replace(",", "")) if features else None
    status["status"] = "passed" if process.returncode == 0 and not any((status["timeout"], status["logBudgetExceeded"], status["fileBudgetExceeded"], status["readerError"])) else "failed"
    return status

def require_runtime_evidence(result: dict, mode: str, log: Path, artifacts: Path) -> None:
    text = log.read_text(encoding="utf-8", errors="replace")
    counters = result.get("instrumentedCounters")
    verified = type(counters) is int and counters > 0
    if mode == "fuzz":
        runs = result.get("completedRuns")
        verified = verified and type(runs) is int and runs > 0 and any(
            type(result.get(key)) is int and result[key] > 0 for key in ("coveredEdges", "features"))
    elif mode == "replay":
        verified = verified and bool(re.search(r"^Executed .+ in \d+ ms\s*$", text, re.MULTILINE))
    elif mode == "minimize":
        # A produced minimization candidate still needs a separate crash replay.
        candidate = artifacts / "minimized.bin"
        verified = verified and candidate.is_file() and candidate.stat().st_size <= 65536
        result["minimizationCandidateProduced"] = bool(verified)
        result["minimizedCrashReproduced"] = False
    else:
        verified = False
    result["mode"] = mode
    result["runtimeEvidenceVerified"] = bool(verified)
    result["runtimeEvidenceIssue"] = None if verified else "missing_mode_specific_runtime_evidence"
    if not verified:
        result["status"] = "failed"

def main() -> int:
    source = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary-dir", type=Path, default=source / "work/local_fuzz_candidate/build/Release")
    parser.add_argument("--output-root", type=Path, default=source / "work/local_fuzz_candidate/runs")
    parser.add_argument("--target", choices=("all", "policy", "replay"), default="all")
    parser.add_argument("--runs", type=int, default=100000)
    parser.add_argument("--seconds", type=int, default=20)
    parser.add_argument("--seed", type=int, default=20261029)
    parser.add_argument("--replay", type=Path)
    parser.add_argument("--minimize", type=Path)
    options = parser.parse_args()
    if not 1 <= options.runs <= MAX_RUNS or not 1 <= options.seconds <= MAX_SECONDS or not 1 <= options.seed <= 0xFFFFFFFF:
        parser.error("run/time/seed budget is outside its supported range")
    if options.replay and options.minimize:
        parser.error("choose replay or minimization")
    if (options.replay or options.minimize) and options.target == "all":
        parser.error("an artifact requires its explicit policy or replay target")
    artifact = (options.replay or options.minimize)
    if artifact and (not artifact.is_file() or artifact.stat().st_size > 65536):
        parser.error("artifact is missing or exceeds 65536 bytes")
    output_root = options.output_root.resolve()
    work = (source / "work").resolve()
    if output_root != work and work not in output_root.parents:
        parser.error("fuzz output must stay inside this source tree's work directory")
    for branch in ("自用", "rf"):
        release = (source.parent / branch / "Release").resolve()
        if output_root == release or release in output_root.parents:
            parser.error("fuzz output cannot be placed in a tester Release directory")
    output_root.mkdir(parents=True, exist_ok=True)
    run = output_root / (datetime.now(timezone.utc).strftime("%Y%m%d_%H%M%S") + "_" + uuid.uuid4().hex)
    run.mkdir()
    before = frozen_artifacts(source)
    seed_manifest = create(source, run / "corpus")
    (run / "seed_manifest.json").write_text(json.dumps(seed_manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    results = {}
    environment = os.environ.copy()
    environment["PATH"] = str(options.binary_dir.resolve()) + os.pathsep + environment.get("PATH", "")
    environment["ASAN_OPTIONS"] = "abort_on_error=1:detect_leaks=0:symbolize=1"
    targets = TARGETS if options.target == "all" else {options.target: TARGETS[options.target]}
    for target, name in targets.items():
        binary = options.binary_dir.resolve() / name
        if not binary.is_file():
            raise FileNotFoundError(f"Build the independent fuzz project first: {binary}")
        failures = run / (target + "_artifacts")
        failures.mkdir()
        arguments = [str(binary), f"-seed={options.seed}", "-max_len=65536", "-timeout=2", "-rss_limit_mb=1024", "-malloc_limit_mb=128",
                     f"-artifact_prefix={failures}{os.sep}"]
        if options.replay:
            arguments += [str(options.replay.resolve()), "-runs=1"]
        elif options.minimize:
            arguments += [str(options.minimize.resolve()), "-minimize_crash=1", f"-max_total_time={options.seconds}",
                          f"-exact_artifact_path={failures / 'minimized.bin'}"]
        else:
            arguments += [str(run / "corpus" / target), f"-runs={options.runs}", f"-max_total_time={options.seconds}"]
        results[target] = execute(arguments, run / (target + ".log"), min(options.seconds + 10, 55), environment, run)
        mode = "replay" if options.replay else "minimize" if options.minimize else "fuzz"
        require_runtime_evidence(results[target], mode, run / (target + ".log"), failures)
        results[target]["binarySha256"] = digest(binary)
        results[target]["failureArtifacts"] = [{"name": item.name, "bytes": item.stat().st_size, "sha256": digest(item)}
                                                for item in failures.iterdir() if item.is_file()]
    after = frozen_artifacts(source)
    summary = {"scope": "owned_value_coverage_guided_fuzzing_not_game_testing", "instrumentation": "MSVC libFuzzer + AddressSanitizer",
               "seed": options.seed, "requestedRunsPerTarget": options.runs, "secondsPerTarget": options.seconds,
               "maximumInputBytes": 65536, "maximumLogBytes": MAX_LOG_BYTES, "results": results,
               "maximumRunFiles": MAX_RUN_FILES, "maximumRunBytes": MAX_RUN_BYTES,
               "fileMonitorIntervalMs": 100,
               "frozenTesterArtifactsBefore": before, "frozenTesterArtifactsAfter": after,
               "frozenTesterArtifactsUnchanged": before == after, "gameAccessed": False, "networkSent": False,
               "productionDllLoaded": False, "runDirectory": str(run)}
    (run / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return 0 if before == after and all(value["status"] == "passed" for value in results.values()) else 1

if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError) as error:
        print(f"Local fuzz setup failed: {error}", file=sys.stderr)
        raise SystemExit(2)
