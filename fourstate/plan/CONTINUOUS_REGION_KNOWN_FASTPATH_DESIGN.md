<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Continuous-region known-input fast path

Status: measured; first emitted transform rejected by the Stage B performance gate.  The accepted
compiler remains on the complete per-assignment A/B lowering described below.

## Purpose

Fastfwd's known-value four-state model is correct but about 7.8x slower than the two-state model.
Sampling and generated-code measurements show that the dominant cost is duplicated A/B statement
graphs in continuous combinational logic, not scheduler iteration count, assertion reporting, or
the unavoidable second storage plane.  This experiment keeps the canonical A/B representation and
the complete lowering as the slow path.  It adds a compact alternative only when runtime boundary
values are known.

This is a compiler optimization, not a Fastfwd-specific rewrite.  Eligibility is defined entirely
by AST semantics.  External project sources are never changed.

## Semantic contract

For an eligible acyclic continuous region, let `boundary_b` be the exact B-plane bits read from
outside the region.  The generated process has this meaning:

```text
if (reduce_or(boundary_b)) {
    execute the existing complete A/B lowering
} else {
    evaluate the original expression graph using A-plane values
    write every corresponding B-plane destination to zero
}
```

The fast branch is legal only when all operations in the region map known inputs to known outputs.
It does not infer that a signal is permanently two-state.  A B-only boundary transition is an
ordinary dependency of the region guard and therefore schedules reevaluation.  Returning from an
unknown boundary to a known boundary also reevaluates the region and clears its destination B
planes.

The complete branch remains the correctness oracle inside the generated model.  If eligibility or
ownership is uncertain, the assignment remains on that branch only.

## Ownership and access keys

An access key contains:

- module and root `AstVar` identity;
- hierarchical identity, if any;
- packed member identity;
- every constant unpacked-array index;
- every constant packed slice `(lsb, width)`.

Dynamic indices, invalid constant selections, associative/dynamic containers, and opaque
hierarchical accesses are not keys and reject the candidate.  Two writes are independent only when
their keys are provably disjoint.  Exact duplicates and overlapping packed slices are multi-writer
objects and stay on the existing resolver path.  Whole-object writes overlap every selection below
that object.

The first prototype accepts only one writer for each exact destination and rejects any destination
participating in a multi-driver resolver.  It does not create a second resolver implementation.

## Region construction

The analyzer runs on the width-resolved source AST before four-state expressions are expanded.
Each eligible continuous assignment is one graph vertex.  A directed edge `u -> v` exists when `v`
reads an access written by `u`; conservative overlap creates an edge too.  Strongly connected
components containing an edge, including self-edges, are rejected and retain the complete path.
The remaining connected acyclic components are regions.

For each region, reads not produced by another vertex in that region are boundary reads.  Their
corresponding B-plane expressions form one balanced OR guard.  Constants and two-state reads add no
guard input.  The guard is shared by every assignment in the region; repeating the same mask test
at every leaf is outside the performance design.

## Fast expression construction

The fast body is cloned from the original, already width-resolved RHS, not reconstructed from the
expanded A/B expressions.  A dedicated visitor:

- replaces four-state variable leaves with their A-plane variables;
- retains two-state leaves unchanged;
- converts integral result dtypes to two-state planes while preserving width and signedness;
- preserves source evaluation order for the admitted pure expression nodes;
- rejects function/task calls, timing, dynamic selection, side effects, and every node not on an
  explicit known-input-safe allowlist.

Known-input-safe does not mean merely `isPure()`.  Division/modulus with a runtime zero divisor,
out-of-range dynamic selects, casts or helpers that manufacture X/Z, and unsupported four-state
system operations are excluded even when pure.

## Slow-branch placement

Existing four-state lowering creates statement temporaries before the final A/B assignments.  For
an eligible root those statements must be collected through the existing expression-precalculation
interface and inserted inside the slow branch.  Wrapping only the final assignment would execute
the expensive graph unconditionally and provide no useful fast path.

The containing `AstAlways` retains continuous-assignment scheduling semantics.  The branch body is
represented as a CFG-capable combinational process with ordinary internal A/B assignments.  The
region guard is itself continuously driven from the B-plane boundary dependencies.  No timing
control or user-visible process is introduced.

## Explicit exclusions for Stage B

- continuous delays and procedural timing;
- multi-driver targets and resolver outputs;
- combinational SCCs;
- dynamic packed or unpacked indices;
- impure expressions and all function/task calls;
- operations not proven to map known inputs to known outputs;
- sequential and NBA assignments;
- force/release and VPI-forced internal destinations;
- strength, tran/rtran, trireg, UDP, and other non-R2 net semantics.

These exclusions preserve the accepted complete path.  They are optimization exclusions, not new
user diagnostics.

## Stage A measurement gate

Before emission, the stricter analyzer records deterministic statistics for Fastfwd:

- source and lowered operation coverage after single-writer and SCC rejection;
- exact versus conservative access matches;
- region count and boundary guard words;
- rejection counts by reason.

Proceed only if eligible work is at least 30% of the measured 57,365 lowered operations and guard
words are at most 20% of the estimated skipped work.  Measurement must use `--lint-only --stats`,
must not change generated C++, and its temporary instrumentation is removed after recording the
result.

### Conservative base-variable control measurement

A temporary analyzer intentionally collapsed every fixed-array element and packed slice onto its
base variable, rejected multiple writers at that granularity, and then ran an SCC check.  Across
the Fastfwd module templates it observed 721 continuous roots but retained only 95 roots containing
1,103 source-expression operations; it found no cycle among those survivors.  This is far below
the frozen coverage gate and confirms that exact element/slice ownership is required for Stage B.
The measurement used `--lint-only --stats`; the compiler probe was removed immediately afterwards.

### Exact-access measurement

The exact constant packed-slice and fixed-unpacked-element analyzer retained all 721 continuous
roots, containing 16,137 source-expression operations.  Flattened interval-union ownership proved
aggregate reads without enumerating individual bits.  No root was rejected for overlapping
writers, incomplete aggregate coverage, or an SCC.  Based on the previously measured ratio between
source and lowered operations, this represents about 32.6% of the full 57,365-operation workload
and passed the 30% discovery threshold.

This result proves that a structural experiment was worthwhile; it does not prove that the emitted
shape is faster.

### Rejected combined-region emission

The first emission prototype formed one process per connected acyclic region.  Each process used a
shared B-boundary guard, retained the complete A/B lowering in its slow branch, and evaluated a
compact clone of the original RHS in its known-input branch.  It also enforced all-or-none ownership
for every continuous-writer group; this was required to avoid splitting X/Z and known drivers of one
object between resolver and procedural paths.

The focused bitwise, unpacked-array, dynamic-select, function-expression, and multi-driver/port
tests passed, and the two-million-cycle Fastfwd result exactly matched the accepted checksum:

```text
outputs=2856675 checksum=fde89ba3ef948b85 bkpr_unknown=0 out_valid_unknown=0
```

However, its first performance run took 47.43 seconds versus the accepted B2 median of about
19.5 seconds.  The generated model report was 23.496 MB and the build took 9.03 seconds, so build
cost was not the primary failure.  Combining independent continuous roots into large guarded
procedures defeated existing scheduling and generated-code locality enough to make simulation about
2.43x slower than accepted B2.  This misses both the required 20% improvement and the B2/B1 ratio
gate, so the emitted transform was removed.  Its build directory was moved to the Trash; only this
measurement and design evidence remain.

## Stage B correctness tests

The focused regression must distinguish all control transitions:

1. all-known input computes the same A value and clears an old B destination;
2. a boundary change affecting only B selects the slow branch and propagates X/Z;
3. returning B to zero selects the fast branch and restores a known result;
4. constant packed slices and fixed unpacked elements do not contaminate siblings;
5. overlapping/whole-object writers remain on the complete resolver path;
6. a combinational loop is excluded and retains existing convergence behavior;
7. an impure function is evaluated exactly once and remains slow;
8. a known-input-to-X operation remains slow;
9. normal and `--fno-inline` configurations agree;
10. existing smoke, numeric, lowering, scheduling, nets, and negative suites remain green.

## Stage B performance and size gates

Use the locked two-million-cycle Fastfwd workload and preserve exactly:

```text
outputs=2856675 checksum=fde89ba3ef948b85 bkpr_unknown=0 out_valid_unknown=0
```

Run seven alternating warm samples.  Accept only if:

- candidate B2 improves accepted B2 simulation median by at least 20%;
- candidate B2/B1 is at most 5x;
- generated hot C++ is at most 1.5x the accepted B2 size;
- build time and peak RSS are each at most 1.2x accepted B2;
- all Stage B correctness tests pass.

If any gate fails, revert emitted compiler/test changes for the prototype and retain only measured
design evidence.  Do not weaken semantics, modify Fastfwd, or change the frozen performance budget
to make the candidate pass.
