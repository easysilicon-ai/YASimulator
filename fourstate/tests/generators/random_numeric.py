#!/usr/bin/env python3
# DESCRIPTION: Generate independently evaluated random four-state numeric expressions
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import argparse
import pathlib
import random


STATES = "01xz"
WIDTHS = (1, 2, 7, 8, 15, 16, 31, 32, 33, 63, 64, 65, 127, 128, 129, 257)
OPERATIONS = ("not", "and", "or", "xor", "cond", "caseeq", "caseneq", "eq", "neq",
              "add", "sub", "mul", "ult", "ule", "slt", "sle")


def possibilities(value):
    return (0,) if value == "0" else (1,) if value == "1" else (0, 1)


def collapse(values):
    return "1" if values == {1} else "0" if values == {0} else "x"


def bit_binary(lhs, rhs, operation):
    return collapse({operation(a, b) for a in possibilities(lhs) for b in possibilities(rhs)})


def bitwise(lhs, rhs, operation):
    return "".join(bit_binary(a, b, operation) for a, b in zip(lhs, rhs))


def bit_not(value):
    return "".join(collapse({1 - item for item in possibilities(bit)}) for bit in value)


def conditional(condition, lhs, rhs):
    if condition == "1":
        return lhs
    if condition == "0":
        return rhs
    return "".join(a if a == b else "x" for a, b in zip(lhs, rhs))


def ordinary_equal(lhs, rhs):
    if any(a in "01" and b in "01" and a != b for a, b in zip(lhs, rhs)):
        return "0"
    if any(a in "xz" or b in "xz" for a, b in zip(lhs, rhs)):
        return "x"
    return "1"


def known_unsigned(value):
    return int(value, 2)


def known_signed(value):
    unsigned = known_unsigned(value)
    return unsigned - (1 << len(value)) if value[0] == "1" else unsigned


def arithmetic(lhs, rhs, operation):
    width = len(lhs)
    if any(bit in "xz" for bit in lhs + rhs):
        return "x" * width
    mask = (1 << width) - 1
    value = operation(known_unsigned(lhs), known_unsigned(rhs)) & mask
    return f"{value:0{width}b}"


def literal(value):
    return f"{len(value)}'b{value}"


def random_value(rng, width):
    return "".join(rng.choices(STATES, weights=(3, 3, 2, 2), k=width))


def generate_case(rng, case_id):
    width = rng.choice(WIDTHS)
    operation = rng.choice(OPERATIONS)
    lhs = random_value(rng, width)
    rhs = random_value(rng, width)
    prefix = []
    if operation == "not":
        prefix.append(f"a{width} = {literal(lhs)};")
        expression = f"~a{width}"
        expected = bit_not(lhs)
    elif operation in ("and", "or", "xor"):
        prefix.extend((f"a{width} = {literal(lhs)};", f"b{width} = {literal(rhs)};"))
        symbols = {"and": "&", "or": "|", "xor": "^"}
        functions = {"and": lambda a, b: a & b, "or": lambda a, b: a | b,
                     "xor": lambda a, b: a ^ b}
        expression = f"a{width} {symbols[operation]} b{width}"
        expected = bitwise(lhs, rhs, functions[operation])
    elif operation == "cond":
        condition = rng.choice(STATES)
        prefix.extend((f"condition = 1'b{condition};", f"a{width} = {literal(lhs)};",
                       f"b{width} = {literal(rhs)};"))
        expression = f"condition ? a{width} : b{width}"
        expected = conditional(condition, lhs, rhs)
    elif operation in ("caseeq", "caseneq"):
        prefix.extend((f"a{width} = {literal(lhs)};", f"b{width} = {literal(rhs)};"))
        equal = lhs == rhs
        expected = "1" if equal == (operation == "caseeq") else "0"
        expression = f"a{width} {'===' if operation == 'caseeq' else '!=='} b{width}"
    elif operation in ("eq", "neq"):
        prefix.extend((f"a{width} = {literal(lhs)};", f"b{width} = {literal(rhs)};"))
        expected = ordinary_equal(lhs, rhs)
        if operation == "neq" and expected != "x":
            expected = "1" if expected == "0" else "0"
        expression = f"a{width} {'==' if operation == 'eq' else '!='} b{width}"
    elif operation in ("add", "sub", "mul"):
        prefix.extend((f"a{width} = {literal(lhs)};", f"b{width} = {literal(rhs)};"))
        functions = {"add": lambda a, b: a + b, "sub": lambda a, b: a - b,
                     "mul": lambda a, b: a * b}
        symbols = {"add": "+", "sub": "-", "mul": "*"}
        expected = arithmetic(lhs, rhs, functions[operation])
        expression = f"a{width} {symbols[operation]} b{width}"
    else:
        # Relational operators return X when either operand contains X/Z.
        signed = operation.startswith("s")
        prefix.extend((f"{'s' if signed else ''}a{width} = {literal(lhs)};",
                       f"{'s' if signed else ''}b{width} = {literal(rhs)};"))
        if any(bit in "xz" for bit in lhs + rhs):
            expected = "x"
        else:
            convert = known_signed if signed else known_unsigned
            compare = (lambda a, b: a < b) if operation.endswith("lt") else (lambda a, b: a <= b)
            expected = "1" if compare(convert(lhs), convert(rhs)) else "0"
        expression = (f"{'s' if signed else ''}a{width} "
                      f"{'<' if operation.endswith('lt') else '<='} "
                      f"{'s' if signed else ''}b{width}")
    check = f"if (({expression}) !== {literal(expected)}) fail({case_id});"
    return "    " + " ".join((*prefix, check))


def generate(seeds, cases_per_seed):
    declarations = ["  logic condition;"]
    for width in WIDTHS:
        declarations.append(f"  logic [{width - 1}:0] a{width}, b{width};")
        declarations.append(f"  logic signed [{width - 1}:0] sa{width}, sb{width};")
    cases = []
    case_id = 0
    for seed in range(seeds):
        rng = random.Random(seed)
        for _ in range(cases_per_seed):
            cases.append(generate_case(rng, case_id))
            case_id += 1
    return "\n".join((
        "// Generated by fourstate/tests/generators/random_numeric.py",
        "module t;",
        *declarations,
        "  task automatic fail(input int id);",
        '    $write("%%Error: random four-state numeric mismatch id=%0d\\n", id);',
        "    $stop;",
        "  endtask",
        "  initial begin",
        *cases,
        f'    $write("*-* All Finished *-* cases={case_id}\\n");',
        "    $finish;",
        "  end",
        "endmodule",
        "",
    ))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", required=True)
    parser.add_argument("--seeds", type=int, default=20)
    parser.add_argument("--cases-per-seed", type=int, default=1000)
    args = parser.parse_args()
    output = pathlib.Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(generate(args.seeds, args.cases_per_seed), encoding="utf-8")


if __name__ == "__main__":
    main()
