<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Packed Pair Expression Fast Path (Rejected Prototypes)

Status: rejected and reverted.

## Objective

Reduce the generated-code and runtime cost of common known-value RTL without changing Verilator's
accepted four-state storage or interface contract. Persistent values remain two equal-width
two-state planes using the canonical A/B encoding. Only a pure intermediate expression island may
use a temporary packed representation:

```text
packed = A | (B << width)
```

The first implementation is limited to result widths from 1 through 32, so the packed value fits
in one 64-bit C++ scalar. It is an optimization of the existing lowering, not a new language value
model and not a third state plane.

## Why This Insertion Point

The accepted lowering currently materializes most A and B subexpressions separately before DFG.
Fastfwd consequently grows from about 21,989 to 130,458 hot generated C++ lines and contains about
64,697 four-state temporary occurrences. A previous two-output helper made this worse because it
forced both results into statements before DFG could preserve or rediscover the original DAG.

A packed pair keeps one expression result per original bitwise node. Nested pair helpers remain a
single expression tree for the C++ optimizer, while only the maximal island result is materialized.
The island exits through ordinary A/B projections, so scheduling, dependencies, trace, DPI/VPI,
and storage continue to see the established planes.

## Initial Accepted Subset

- Pure packed integral expressions with widths 1 through 32.
- Bitwise `&`, `|`, `^`, and `~` nodes whose operands have already been width-checked.
- Variable, constant, and already-lowered pure leaf values that can be read without changing
  evaluation count.
- A maximal eligible island produces one packed temporary; its A and B projections may be reused.

Everything else uses the existing lowering. In particular, the first prototype excludes impure
function calls, expression statements, dynamic selects, short-circuit operators, conditionals,
arithmetic that may create X from known operands, timing controls, event expressions, NBA-specific
snapshot handling, and multi-driver resolution.

## Correctness Invariants

1. Each source operand is evaluated exactly as often as in the accepted lowering.
2. The packed helper implements the canonical A/B truth table for all 16 one-bit operand pairs.
3. No packed value escapes into a user variable, port, trace, DPI/VPI object, or assertion sample.
4. The island result is split with an exact width mask; unused high bits are zero.
5. Disabling the optimization produces byte-for-byte equivalent observable HDL results.
6. Unsupported or excluded shapes fall back; the optimization never expands the claimed feature
   surface.

## Checkpoints and Rejection Rule

1. Exhaustive one-bit `&`, `|`, `^`, and `~`, plus widths 8 and 32 with X and Z patterns.
2. Existing impure-function, system-function, case/equality, wide, and cross-CFunc regressions.
3. Compare generated hot source and temporary counts on Fastfwd.
4. Run the fixed 20,000-cycle checksum probe, then the two-million-cycle gate only if the first
   probe improves.

Reject and revert the prototype unless it both reduces hot temporary count and improves runtime.
Do not compensate for a failed result by relaxing substitution, changing expected output, editing
Fastfwd, or broadening the island in the same experiment.

## Measured Result

The first prototype represented a maximal island with nested pure `AstCExpr` runtime helper calls.
It passed the focused semantic tests and the 20,000-cycle Fastfwd checksum, but failed both
optimization gates:

- hot generated C++ grew from about 130,458 to 149,427 lines;
- ordinary four-state temporary occurrences grew from about 64,697 to 84,112, with another 16,050
  packed-pair temporary occurrences;
- the short Fastfwd CPU measurement regressed from roughly 0.23 to 0.275 seconds.

The cause is architectural: `AstCExpr` is opaque to DFG, so 8,246 nested helper calls replaced an
optimizable arithmetic DAG with black boxes and added pack/unpack boundaries. The implementation
was fully reverted. A future paired representation must use DFG-visible nodes (or native DFG pair
vertices); it must not encode the island as runtime helper text.

## Standard-AST Prototype

A second prototype represented each 1--32-bit pure `&`, `|`, `^`, and `~` result as a standard
`AstConcat` of the X/Z and value planes, with `AstSel` projections at consumers. It used only
ordinary DFG-visible AST nodes and retained separate A/B storage at every user-visible boundary.
An exhaustive one-bit truth-table test plus 7-, 31-, and 32-bit nested runtime expressions passed,
as did the case, impure-function, system-function, wide, port, dynamic-container, unpacked-array,
and cross-CFunc focused regressions.

The small structural metrics moved in the intended direction:

- hot Fastfwd C++ fell from about 130,458 to 126,756 lines;
- ordinary four-state temporary occurrences fell from about 64,697 to 56,994, with 11,114 packed
  pair temporaries;
- the 20,000-cycle probe appeared to improve from roughly 0.23 to 0.20 seconds.

However, alternating two-million-cycle runs gave a 19.70-second candidate median versus a
19.01-second baseline median, so the candidate was about 3.6% slower despite reducing total
generated source from 24.519 to 23.700 MB. Both models produced the same `fde89ba3ef948b85`
checksum. The short result was noise or startup-dominated, and the extra pair construction did not
reduce steady-state work. This prototype was therefore also reverted. The truth-table regression
remains because it independently checks the bitwise A/B formulas; it does not assert that an
optimization is active.

The next paired experiment must operate inside DFG (one vertex with two coordinated outputs, or an
equivalent representation that can optimize value/XZ consumers together). Repacking two ordinary
AST planes before DFG is not enough to meet the representative-design performance gate.
