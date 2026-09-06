#!/usr/bin/env python3
# DESCRIPTION: Independent scalar four-state reference model
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

"""Small reference model intentionally not expressed in Verilator's A/B formulas."""

from enum import Enum
from itertools import product


class State(str, Enum):
    ZERO = "0"
    ONE = "1"
    X = "x"
    Z = "z"


STATES = tuple(State)


def _possibilities(value):
    if value == State.ZERO:
        return frozenset((0,))
    if value == State.ONE:
        return frozenset((1,))
    return frozenset((0, 1))


def _collapse(values):
    return State.ONE if values == {1} else State.ZERO if values == {0} else State.X


def bit_not(value):
    return _collapse({1 - item for item in _possibilities(value)})


def _binary(lhs, rhs, operation):
    outcomes = {operation(a, b) for a, b in product(_possibilities(lhs), _possibilities(rhs))}
    return _collapse(outcomes)


def bit_and(lhs, rhs):
    return _binary(lhs, rhs, lambda a, b: a & b)


def bit_or(lhs, rhs):
    return _binary(lhs, rhs, lambda a, b: a | b)


def bit_xor(lhs, rhs):
    return _binary(lhs, rhs, lambda a, b: a ^ b)


def conditional(condition, if_true, if_false):
    """Evaluate a scalar integral conditional, including the unknown merge rule."""
    if condition == State.ONE:
        return if_true
    if condition == State.ZERO:
        return if_false
    return if_true if if_true == if_false else State.X


def resolve_equal_strength(drivers):
    """Resolve scalar wire drivers while preserving the all-Z result."""
    active = [driver for driver in drivers if driver != State.Z]
    if not active:
        return State.Z
    if any(driver == State.X for driver in active):
        return State.X
    if all(driver == active[0] for driver in active):
        return active[0]
    return State.X


def encode_ab(value):
    """Encode only at the interface; operator definitions above do not use this table."""
    return {
        State.ZERO: (0, 0),
        State.ONE: (1, 0),
        State.Z: (0, 1),
        State.X: (1, 1),
    }[value]
