#!/usr/bin/env python3
# DESCRIPTION: Reproducible four-state validation runner
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import argparse
import datetime
import json
import os
import pathlib
import shutil
import subprocess
import sys
import time


ROOT = pathlib.Path(__file__).resolve().parents[1]
SCHEMA_VERSION = 1


def _candidate(candidate):
    candidate_root = ROOT if candidate in ("current", "worktree") else pathlib.Path(candidate)
    candidate_root = candidate_root.resolve()
    if not (candidate_root / "bin" / "verilator").is_file():
        raise RuntimeError(f"candidate has no bin/verilator: {candidate_root}")
    sha = subprocess.run(["git", "rev-parse", "HEAD"], cwd=candidate_root, check=True,
                         capture_output=True, text=True).stdout.strip()
    dirty = subprocess.run(["git", "status", "--porcelain"], cwd=candidate_root, check=True,
                           capture_output=True, text=True).stdout.strip()
    return candidate_root, sha + ("+dirty" if dirty else "")


def _report_dir(candidate_sha):
    safe_sha = candidate_sha.replace("+", "_")
    run_id = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    parent = ROOT / "fourstate" / "reports" / safe_sha
    suffix = 0
    while True:
        report = parent / (run_id if not suffix else f"{run_id}_{suffix}")
        try:
            report.mkdir(parents=True)
            return report
        except FileExistsError:
            suffix += 1


def _result(test_id, candidate_sha, mode, optimization, oracle, argv, seed=0):
    return {
        "test_id": test_id,
        "candidate_sha": candidate_sha,
        "mode": mode,
        "optimization": optimization,
        "oracle": oracle,
        "seed": seed,
        "command_argv": [str(item) for item in argv],
        "status": "not_run",
        "expected": "exit 0",
        "actual": None,
        "duration_seconds": None,
        "first_bad_stage": None,
        "artifacts": [],
    }


def _run_command(result, cwd, report, timeout, expected_returncode=0):
    log = report / f"{result['test_id']}.log"
    env = os.environ.copy()
    env.update({"LC_ALL": "C", "LANG": "C", "VERILATOR_ROOT": str(cwd),
                "MAKEFLAGS": "AR=/usr/bin/ar", "FOURSTATE_SEED": str(result["seed"])})
    started = time.monotonic()
    try:
        completed = subprocess.run(result["command_argv"], cwd=cwd, env=env, text=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   timeout=timeout)
        output = completed.stdout
        result["actual"] = f"exit {completed.returncode}"
        result["status"] = "passed" if completed.returncode == expected_returncode else "failed"
        if completed.returncode < 0:
            result["status"] = "crash"
            result["first_bad_stage"] = "crash"
        elif completed.returncode != expected_returncode:
            result["first_bad_stage"] = "compile_or_simulation"
    except subprocess.TimeoutExpired as exc:
        def as_text(value):
            return value.decode(errors="replace") if isinstance(value, bytes) else value or ""
        output = as_text(exc.stdout) + as_text(exc.stderr)
        result["actual"] = "timeout"
        result["status"] = "timeout"
        result["first_bad_stage"] = "timeout"
    except OSError as exc:
        output = str(exc) + "\n"
        result["actual"] = f"infrastructure error: {exc}"
        result["status"] = "error"
        result["first_bad_stage"] = "infrastructure"
    result["duration_seconds"] = round(time.monotonic() - started, 6)
    log.write_text(output, encoding="utf-8")
    try:
        artifact = log.relative_to(ROOT)
    except ValueError:
        artifact = log
    result["artifacts"].append(str(artifact))


def _write_report(report, command, results, infrastructure=None):
    payload = {
        "schema_version": SCHEMA_VERSION,
        "command": command,
        "created_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "infrastructure": infrastructure or {},
        "results": results,
    }
    path = report / "results.json"
    path.write_text(json.dumps(payload, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(path)


def _status(results):
    if not results:
        return 1
    if any(item["status"] == "error" for item in results):
        return 2
    if any(item["status"] in ("failed", "timeout", "crash") for item in results):
        return 1
    return 0


def _bench_status(results):
    status = _status(results)
    if status:
        if status == 1 and all(item["status"] == "passed"
                               or item["first_bad_stage"] == "performance"
                               for item in results):
            return 3
        return status
    return 0


def _test(args):
    candidate_root, sha = _candidate(args.candidate)
    suites = json.loads((ROOT / "fourstate" / "suites.json").read_text(encoding="utf-8"))
    tests = suites["suites"].get(args.suite)
    if not tests:
        raise RuntimeError(f"unknown or empty suite: {args.suite}")
    report = _report_dir(sha)
    results = []
    for name in tests:
        if name == "@python_oracle":
            argv = [sys.executable,
                    str(candidate_root / "fourstate/tests/oracle/selftest.py")]
            result = _result("ORACLE_PY_SELFTEST", sha, "fourstate", "reference",
                             f"python-{sys.version_info.major}.{sys.version_info.minor}", argv,
                             args.seed)
        else:
            driver = candidate_root / "test_regress" / "t" / f"{name}.py"
            if not driver.is_file():
                result = _result(name, sha, "fourstate", "default", "verilator-regression", [])
                result.update(status="error", actual=f"missing driver: {driver}",
                              first_bad_stage="infrastructure")
                results.append(result)
                continue
            argv = [str(driver), "--vlt", "--quiet", "--driver-clean"]
            result = _result(name, sha, "fourstate", "default", "self-checking regression", argv,
                             args.seed)
        _run_command(result, candidate_root, report, args.timeout)
        results.append(result)
    _write_report(report, f"test --suite {args.suite}", results)
    return _status(results)


def _baseline(args):
    lock_path = pathlib.Path(args.lock).resolve()
    lock = json.loads(lock_path.read_text(encoding="utf-8"))
    if lock.get("schema_version") != SCHEMA_VERSION or "workspace" not in lock:
        raise RuntimeError(f"invalid baseline lock schema: {lock_path}")
    candidate_root, sha = _candidate("current")
    report = _report_dir(sha)
    tools = {}
    missing = []
    for tool in ("python3", "iverilog", "vvp"):
        path = shutil.which(tool)
        tools[tool] = {"path": path or "missing", "version": "unavailable"}
        if not path and tool != "python3":
            missing.append(tool)
    tools["python3"]["version"] = sys.version.splitlines()[0]
    for tool, version_arg in (("iverilog", "-V"), ("vvp", "-V")):
        if tools[tool]["path"] == "missing":
            continue
        version_run = subprocess.run([tools[tool]["path"], version_arg], capture_output=True,
                                     text=True)
        lines = (version_run.stdout + version_run.stderr).splitlines()
        tools[tool]["version"] = lines[0] if lines else "unknown"
    pyslang_python = ROOT / "fourstate/tools/pyslang-11.0/bin/python"
    pyslang_check = None
    if pyslang_python.is_file():
        pyslang_check = subprocess.run([pyslang_python, "-c",
                                        "import pyslang; print(pyslang.__version__)"],
                                       capture_output=True, text=True)
    if pyslang_check is None or pyslang_check.returncode:
        tools["pyslang"] = {"path": "missing", "version": "unavailable"}
        missing.append("pyslang")
    else:
        pyslang_version = pyslang_check.stdout.strip()
        tools["pyslang"] = {"path": str(pyslang_python),
                            "version": f"pyslang {pyslang_version}"}
    argv = [sys.executable, str(ROOT / "fourstate/tests/oracle/selftest.py")]
    result = _result("ORACLE_PY_SELFTEST", sha, "reference", "reference",
                     f"python-{sys.version_info.major}.{sys.version_info.minor}", argv)
    _run_command(result, candidate_root, report, 60)
    results = [result]
    runner_argv = [sys.executable, str(ROOT / "fourstate/tests/oracle/runner_selftest.py")]
    runner_result = _result("RUNNER_SELFTEST", sha, "reference", "reference", "python-stdlib",
                            runner_argv)
    _run_command(runner_result, candidate_root, report, 60)
    results.append(runner_result)
    for fault in ("x_to_zero", "z_to_x", "b_only_transition"):
        fault_argv = [sys.executable, str(ROOT / "fourstate/tests/oracle/selftest.py"),
                      "--inject-fault", fault]
        fault_result = _result(f"ORACLE_FAULT_{fault.upper()}", sha, "reference",
                               "fault-injection",
                               f"python-{sys.version_info.major}.{sys.version_info.minor}",
                               fault_argv)
        fault_result["expected"] = "exit 1 with first_mismatch"
        _run_command(fault_result, candidate_root, report, 60, expected_returncode=1)
        results.append(fault_result)
    if "pyslang" not in missing:
        slang_argv = [str(pyslang_python),
                      str(ROOT / "fourstate/tests/oracle/slang_selftest.py")]
        slang = _result("ORACLE_SLANG_SVINT_SELFTEST", sha, "reference", "reference",
                        tools["pyslang"]["version"], slang_argv)
        _run_command(slang, candidate_root, report, 60)
        results.append(slang)
    if "iverilog" not in missing and "vvp" not in missing:
        icarus_argv = [sys.executable,
                       str(ROOT / "fourstate/tests/oracle/icarus_selftest.py")]
        icarus = _result("ORACLE_ICARUS_SELFTEST", sha, "reference", "reference",
                         tools["iverilog"]["version"], icarus_argv)
        _run_command(icarus, candidate_root, report, 60)
        results.append(icarus)
    if missing:
        external = _result("EXTERNAL_ORACLE_TOOLS", sha, "reference", "reference",
                           "slang-and-icarus", [])
        external["status"] = "error"
        external["expected"] = "slang, iverilog, and vvp available"
        external["actual"] = "missing required external oracle tools: " + ", ".join(missing)
        external["duration_seconds"] = 0
        external["first_bad_stage"] = "infrastructure"
        results.append(external)
    _write_report(report, f"baseline --lock {lock_path}", results,
                  {"lock_schema_version": lock.get("schema_version"), "tools": tools})
    return _status(results)


def _regress(args):
    candidate_root, sha = _candidate(args.candidate)
    report = _report_dir(sha)
    argv = ["make", "test"]
    result = _result("FULL_TWOSTATE_REGRESSION", sha, args.mode, "default",
                     "verilator full regression", argv)
    _run_command(result, candidate_root, report, args.timeout)
    _write_report(report, f"regress --mode {args.mode}", [result])
    return _status([result])


def _bench(args):
    candidate_root, sha = _candidate(args.candidate)
    manifest_path = pathlib.Path(args.manifest).resolve()
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    entries = manifest.get("benchmarks", [])
    if not entries:
        raise RuntimeError("benchmark manifest is empty")
    report = _report_dir(sha)
    results = []
    for entry in entries:
        result = _result(entry["id"], sha, "benchmark", "manifest",
                         "self-checking benchmark", entry["argv"])
        _run_command(result, candidate_root, report,
                     entry.get("timeout_seconds", args.timeout))
        maximum = entry.get("max_duration_seconds")
        if result["status"] == "passed" and maximum is not None:
            result["expected"] = f"duration <= {maximum} seconds"
            if result["duration_seconds"] > maximum:
                result["status"] = "failed"
                result["actual"] = f"duration {result['duration_seconds']} seconds"
                result["first_bad_stage"] = "performance"
        results.append(result)
    _write_report(report, f"bench --manifest {manifest_path}", results)
    return _bench_status(results)


def main():
    parser = argparse.ArgumentParser(description="Run reproducible four-state validation")
    subparsers = parser.add_subparsers(dest="command", required=True)

    baseline = subparsers.add_parser("baseline")
    baseline.add_argument("--lock", required=True)
    baseline.set_defaults(function=_baseline)

    test = subparsers.add_parser("test")
    test.add_argument("--suite", required=True)
    test.add_argument("--candidate", required=True)
    test.add_argument("--timeout", type=int, default=600)
    test.add_argument("--seed", type=int, default=0)
    test.set_defaults(function=_test)

    regress = subparsers.add_parser("regress")
    regress.add_argument("--candidate", required=True)
    regress.add_argument("--mode", choices=("twostate",), required=True)
    regress.add_argument("--timeout", type=int, default=21600)
    regress.set_defaults(function=_regress)

    bench = subparsers.add_parser("bench")
    bench.add_argument("--candidate", required=True)
    bench.add_argument("--manifest", required=True)
    bench.add_argument("--timeout", type=int, default=600)
    bench.set_defaults(function=_bench)

    args = parser.parse_args()
    try:
        return args.function(args)
    except (OSError, RuntimeError, ValueError, KeyError, json.JSONDecodeError,
            subprocess.CalledProcessError) as exc:
        print(f"fourstate runner infrastructure error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
