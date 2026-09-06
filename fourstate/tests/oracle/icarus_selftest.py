#!/usr/bin/env python3
# DESCRIPTION: Cross-check Icarus four-state results against the independent reference
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import json
import pathlib
import subprocess
import sys
import tempfile

from fourstate_ref import (STATES, bit_and, bit_not, bit_or, bit_xor, conditional,
                           resolve_equal_strength)


SOURCE = pathlib.Path(__file__).with_name("icarus_selftest.v")


def _vector(code):
    return (STATES[code % 4], STATES[(code // 4) % 4])


def _render(vector):
    return "".join(value.value for value in reversed(vector))


def _binary_vector(lhs, rhs, operation):
    return tuple(operation(a, b) for a, b in zip(lhs, rhs))


def _check_output(output):
    counts = {"not": 0, "bin": 0, "cond": 0, "resolve": 0, "vec2": 0}
    for line in output.splitlines():
        fields = line.lower().split()
        if not fields or fields[0] not in counts:
            continue
        kind = fields[0]
        counts[kind] += 1
        if kind == "not":
            ia = int(fields[1])
            expected = bit_not(STATES[ia]).value
            actual = fields[2]
        elif kind == "bin":
            ia, ib = map(int, fields[1:3])
            expected = " ".join(operation(STATES[ia], STATES[ib]).value
                                for operation in (bit_and, bit_or, bit_xor))
            actual = " ".join(fields[3:6])
        elif kind == "cond":
            ia, it, iff = map(int, fields[1:4])
            expected = conditional(STATES[ia], STATES[it], STATES[iff]).value
            actual = fields[4]
        elif kind == "resolve":
            ia, ib, ic = map(int, fields[1:4])
            expected = resolve_equal_strength((STATES[ia], STATES[ib], STATES[ic])).value
            actual = fields[4]
        else:
            ia, ib = map(int, fields[1:3])
            lhs, rhs = _vector(ia), _vector(ib)
            expected = " ".join(_render(_binary_vector(lhs, rhs, operation))
                                for operation in (bit_and, bit_or, bit_xor))
            actual = " ".join(fields[3:6])
        if actual != expected:
            raise AssertionError(f"Icarus mismatch: {line}; expected {expected}")
    expected_counts = {"NOT": 4, "BIN": 16, "COND": 64, "RESOLVE": 64, "VEC2": 256}
    normalized = {name.upper(): count for name, count in counts.items()}
    if normalized != expected_counts:
        raise AssertionError(f"Icarus output is incomplete: {normalized}")
    return normalized


def main():
    with tempfile.TemporaryDirectory(prefix="verilator-fourstate-icarus-") as temporary:
        executable = pathlib.Path(temporary) / "oracle.vvp"
        subprocess.run(["iverilog", "-g2012", "-o", executable, SOURCE], check=True)
        completed = subprocess.run(["vvp", executable], check=True, capture_output=True, text=True)
    counts = _check_output(completed.stdout)
    version = subprocess.run(["iverilog", "-V"], check=True, capture_output=True,
                             text=True).stdout.splitlines()[0]
    print(json.dumps({"status": "passed", "tool": version, "counts": counts}, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
