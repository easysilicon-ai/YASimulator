#!/usr/bin/env python3
# DESCRIPTION: Self-check the independent scalar four-state oracle
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import argparse
import json
import sys
from itertools import product

from fourstate_ref import (STATES, State, bit_and, bit_not, bit_or, bit_xor, conditional,
                           encode_ab, resolve_equal_strength)


def _vector_values(width):
    return tuple(product(STATES, repeat=width))


def _vector_binary(lhs, rhs, operation):
    return tuple(operation(a, b) for a, b in zip(lhs, rhs))


def _first_mismatch(expected, actual):
    return next((index for index, pair in enumerate(zip(expected, actual))
                 if pair[0] != pair[1]), None)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--inject-fault", choices=("x_to_zero", "z_to_x", "b_only_transition"))
    args = parser.parse_args()

    tables = {}
    for name, operation in (("and", bit_and), ("or", bit_or), ("xor", bit_xor)):
        tables[name] = {
            f"{lhs.value}{rhs.value}": operation(lhs, rhs).value
            for lhs, rhs in product(STATES, repeat=2)
        }
        if len(tables[name]) != 16:
            raise AssertionError(f"{name} table is incomplete")
    tables["not"] = {value.value: bit_not(value).value for value in STATES}

    condition_table = {
        f"{condition.value}{if_true.value}{if_false.value}":
            conditional(condition, if_true, if_false).value
        for condition, if_true, if_false in product(STATES, repeat=3)
    }
    if len(condition_table) != 64:
        raise AssertionError("conditional table is incomplete")
    expected_conditions = {"x00": "0", "z11": "1", "x01": "x", "z10": "x"}
    for stimulus, expected in expected_conditions.items():
        if condition_table[stimulus] != expected:
            raise AssertionError(f"conditional mismatch for {stimulus}")

    resolver_table = {
        "".join(driver.value for driver in drivers): resolve_equal_strength(drivers).value
        for drivers in product(STATES, repeat=3)
    }
    if len(resolver_table) != 64:
        raise AssertionError("three-driver resolver table is incomplete")
    expected_resolver = {"zzz": "z", "01z": "x", "11z": "1", "x0z": "x"}
    for stimulus, expected in expected_resolver.items():
        if resolver_table[stimulus] != expected:
            raise AssertionError(f"resolver mismatch for {stimulus}")

    vectors = _vector_values(2)
    vector_counts = {}
    for name, operation in (("and", bit_and), ("or", bit_or), ("xor", bit_xor)):
        vector_table = {
            (lhs, rhs): _vector_binary(lhs, rhs, operation)
            for lhs, rhs in product(vectors, repeat=2)
        }
        if len(vector_table) != 256:
            raise AssertionError(f"two-bit {name} table is incomplete")
        vector_counts[name] = len(vector_table)

    trace = (State.ZERO, State.ONE, State.X, State.Z, State.ZERO)
    expected_encoding = tuple(encode_ab(value) for value in trace)
    x_to_zero = tuple((0, 0) if value == State.X else encode_ab(value) for value in trace)
    z_to_x = tuple(encode_ab(State.X) if value == State.Z else encode_ab(value)
                   for value in trace)
    expected_changes = tuple(expected_encoding[index] != expected_encoding[index - 1]
                             for index in range(1, len(trace)))
    a_only_changes = tuple(expected_encoding[index][0] != expected_encoding[index - 1][0]
                           for index in range(1, len(trace)))
    injected_faults = {
        "x_to_zero": _first_mismatch(expected_encoding, x_to_zero),
        "z_to_x": _first_mismatch(expected_encoding, z_to_x),
        "b_only_transition": _first_mismatch(expected_changes, a_only_changes),
    }
    if any(index is None for index in injected_faults.values()):
        raise AssertionError(f"oracle failed to detect injected fault: {injected_faults}")

    if args.inject_fault:
        print(json.dumps({"status": "failed", "injected_fault": args.inject_fault,
                          "first_mismatch": injected_faults[args.inject_fault]}, sort_keys=True))
        return 1

    print(json.dumps({"status": "passed", "counts": {"binary_scalar": 16,
                                                       "conditional_scalar": 64,
                                                       "resolver_three_driver": 64,
                                                       "binary_two_bit": vector_counts},
                      "tables": tables, "resolver_samples": expected_resolver,
                      "injected_fault_first_mismatch": injected_faults}, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
