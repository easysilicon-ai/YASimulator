#!/usr/bin/env python3
# DESCRIPTION: Cross-check slang SVInt against the independent four-state reference
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import json
import sys
from itertools import product

import pyslang

from fourstate_ref import STATES, bit_and, bit_not, bit_or, bit_xor, conditional


def _svint(vector):
    digits = "".join(value.value for value in reversed(vector))
    return pyslang.SVInt(f"{len(vector)}'b{digits}")


def _render(value):
    return "".join(str(value[index]).lower() for index in reversed(range(value.bitWidth)))


def _vector_values(width):
    return tuple(product(STATES, repeat=width))


def _reference_vector(lhs, rhs, operation):
    return "".join(operation(a, b).value for a, b in reversed(tuple(zip(lhs, rhs))))


def main():
    counts = {"not": 0, "binary_scalar": 0, "conditional_scalar": 0,
              "binary_two_bit": 0}
    for value in STATES:
        actual = _render(~_svint((value,)))
        expected = bit_not(value).value
        if actual != expected:
            raise AssertionError(f"slang NOT mismatch for {value.value}: {actual} != {expected}")
        counts["not"] += 1
    for lhs, rhs in product(STATES, repeat=2):
        for slang_op, reference_op in ((lambda a, b: a & b, bit_and),
                                       (lambda a, b: a | b, bit_or),
                                       (lambda a, b: a ^ b, bit_xor)):
            actual = _render(slang_op(_svint((lhs,)), _svint((rhs,))))
            expected = reference_op(lhs, rhs).value
            if actual != expected:
                raise AssertionError(f"slang scalar mismatch: {lhs.value} {rhs.value}")
        counts["binary_scalar"] += 1
    for condition, if_true, if_false in product(STATES, repeat=3):
        actual = _render(pyslang.SVInt.conditional(_svint((condition,)), _svint((if_true,)),
                                                  _svint((if_false,))))
        expected = conditional(condition, if_true, if_false).value
        if actual != expected:
            raise AssertionError(f"slang conditional mismatch: {condition.value} "
                                 f"{if_true.value} {if_false.value}")
        counts["conditional_scalar"] += 1
    vectors = _vector_values(2)
    for lhs, rhs in product(vectors, repeat=2):
        for slang_op, reference_op in ((lambda a, b: a & b, bit_and),
                                       (lambda a, b: a | b, bit_or),
                                       (lambda a, b: a ^ b, bit_xor)):
            actual = _render(slang_op(_svint(lhs), _svint(rhs)))
            expected = _reference_vector(lhs, rhs, reference_op)
            if actual != expected:
                raise AssertionError(f"slang two-bit mismatch: {lhs} {rhs}")
        counts["binary_two_bit"] += 1
    print(json.dumps({"status": "passed", "tool": f"pyslang {pyslang.__version__}",
                      "counts": counts}, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
