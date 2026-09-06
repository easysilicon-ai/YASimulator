#!/usr/bin/env python3
# DESCRIPTION: Self-check the four-state runner exit and result classifications
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import importlib.util
import json
import pathlib
import sys
import tempfile


ROOT = pathlib.Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("fourstate_runner", ROOT / "fourstate/run.py")
RUNNER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(RUNNER)


def _synthetic(status, first_bad_stage=None):
    result = RUNNER._result("synthetic", "sha", "selftest", "none", "selftest", [])
    result["status"] = status
    result["first_bad_stage"] = first_bad_stage
    return result


def main():
    checks = {
        "empty_is_failure": RUNNER._status([]) == 1,
        "semantic_is_one": RUNNER._status([_synthetic("failed")]) == 1,
        "infrastructure_is_two": RUNNER._status([_synthetic("error")]) == 2,
        "performance_is_three":
            RUNNER._bench_status([_synthetic("failed", "performance")]) == 3,
    }
    with tempfile.TemporaryDirectory(prefix="verilator-fourstate-runner-") as temporary:
        report = pathlib.Path(temporary)
        expected_failure = RUNNER._result("expected_failure", "sha", "selftest", "none",
                                          "selftest", [sys.executable, "-c", "raise SystemExit(1)"])
        RUNNER._run_command(expected_failure, ROOT, report, 10, expected_returncode=1)
        checks["expected_failure_is_pass"] = expected_failure["status"] == "passed"

        timeout = RUNNER._result("timeout", "sha", "selftest", "none", "selftest",
                                 [sys.executable, "-c", "import time; time.sleep(1)"])
        RUNNER._run_command(timeout, ROOT, report, 0.01)
        checks["timeout_is_distinct"] = timeout["status"] == "timeout"

        crash = RUNNER._result("crash", "sha", "selftest", "none", "selftest",
                               [sys.executable, "-c", "import os; os.kill(os.getpid(), 9)"])
        RUNNER._run_command(crash, ROOT, report, 10)
        checks["crash_is_distinct"] = crash["status"] == "crash"
    if not all(checks.values()):
        raise AssertionError(f"runner selftest failed: {checks}")
    print(json.dumps({"status": "passed", "checks": checks}, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
