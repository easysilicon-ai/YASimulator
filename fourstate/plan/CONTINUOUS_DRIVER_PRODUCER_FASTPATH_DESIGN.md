<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Continuous-driver producer fast path

Status: Stage A measurement passed; emitted prototype rejected and reverted.

## Motivation

The connected-region prototype preserved semantics but slowed the two-million-cycle Fastfwd model
from about 19.5 seconds to 47.43 seconds.  Its main structural mistake was replacing many scheduler
owned continuous roots with large guarded procedures.  A successor must preserve the existing
continuous-driver and resolver partition.

## Proposed ownership

For one eligible source `AstAssignW`, create one private producer of a value/XZ pair.  The original
A and B continuous drivers remain `AstAssignW` nodes, keep their driver IDs and selection targets,
and read the private producer outputs:

```text
always_comb begin
    if (any_rhs_xz) begin
        // Existing complete A/B lowering, including its branch-local precalculations.
        producer_a = slow_a;
        producer_b = slow_b;
    end else begin
        producer_a = original width-resolved RHS evaluated on A inputs;
        producer_b = '0;
    end
end

assign original_a_target = producer_a;
assign original_b_target = producer_b;
```

This adds a private producer but does not merge unrelated roots.  Disjoint packed slices and fixed
unpacked elements therefore continue through the existing continuous-driver conflict analysis and
resolver.  Multi-driver nets do not acquire a second resolver or procedural owner.

## Semantic requirements

- The RHS and every impure subexpression retain their SystemVerilog evaluation count.  The first
  prototype rejects every function/task call and side effect.
- The guard contains the exact B-plane counterpart of every four-state RHS read.  B-only changes
  therefore schedule the producer.
- The known branch is legal only for an explicit known-input-to-known-output operator whitelist.
  Division/modulus, dynamic or invalid selection, X/Z constants, timing, force/release, random
  operations, and unknown nodes reject the candidate.
- The slow branch is the existing accepted lowering, including expression precalculations.  It is
  not algebraically rewritten for this optimization.
- Both branches assign both private outputs on every path.  No latch or stale B plane is allowed.
- Continuous delays are excluded.  Sequential and NBA statements are a separate design because
  they require exact A/B snapshot and commit ordering.
- Combinational SCCs are excluded from the first prototype.  A mode transition inside a feedback
  loop must not select different equations at different vertices.

## Why this differs from rejected pair helpers

The private pair is materialized once per source driver, not once per expression node.  Nested
four-state operations remain the accepted slow graph or one compact original known graph.  The
opaque and packed-pair experiments materialized pairs throughout the expression DAG and either hid
the graph from DFG or added pack/unpack work at every node.

## Stage A measurement

Before emission, a read-only analyzer must report:

- eligible roots and source operations under the explicit whitelist;
- exact B guard words after per-root deduplication;
- SCC and unsafe-operation rejections;
- estimated private producer variables and pass-through driver assignments;
- concentration of eligible work in the twelve profiled hot generated functions.

Proceed only if eligible roots cover at least 30% of the measured four-state work and estimated
guard plus pass-through operations are below 40% of the skipped slow operations.  Measurement must
not alter generated AST or C++ and its temporary compiler hooks are removed after recording.

### Fastfwd Stage A result

The read-only probe ran on the post-width, pre-fourstate AST used by the two-million-cycle
Fastfwd benchmark. It used an explicit known-input-safe operator whitelist, rejected dynamic
selectors and calls, and conservatively deduplicated guard reads by source variable. The probe
reported:

| Metric | Result |
|---|---:|
| Four-state continuous roots | 721 |
| Eligible roots after SCC exclusion | 707 |
| Total source expression operations | 7,806 |
| Eligible source expression operations | 7,710 (98.8%) |
| Roots rejected by combinational SCCs | 14 |
| Conservative 32-bit B guard words | 2,316 |
| Private producer variables | 1,414 |
| Pass-through assignments | 1,414 |

No operator-whitelist rejection occurred in this workload; all fourteen rejected roots were SCC
members. Guard words plus pass-through assignments are about 6.1% of the approximately 61,000
extra boolean operations previously measured in accepted B2 versus B1 output. This passes both
Stage A gates (at least 30% work coverage and at most 40% estimated overhead), so one emitted
prototype is authorized. The measurement-only compiler instrumentation was removed immediately
after recording these numbers.

## Stage B gates

The first emitted prototype must pass bitwise truth tables, known/X/Z/known transitions, fixed
array and packed-slice ownership, overlap/multi-driver resolution, function-side-effect exclusion,
cross-CFunc lifetime, event/NBA adjacency, and normal/`--fno-inline` tests.  Fastfwd must retain:

```text
outputs=2856675 checksum=fde89ba3ef948b85 bkpr_unknown=0 out_valid_unknown=0
```

Seven alternating `-O3` warm samples must improve accepted B2 by at least 20%, bring B2/B1 to at
most 5x, keep hot generated C++ at or below 1.5x, and keep build time/RSS at or below 1.2x.  A failed
gate removes the emitted transform and its test-only build artifacts.

### Stage B result

The emitted prototype passed the focused bitwise, port/multi-driver, fixed-unpacked, dynamic, and
function-expression tests. It also completed the two-million-cycle Fastfwd oracle exactly:

```text
outputs=2856675 checksum=fde89ba3ef948b85 bkpr_unknown=0 out_valid_unknown=0
```

The `-O3` build took 9.85 seconds, but simulation took 20.00 seconds. That is statistically no
better than the accepted approximately 19.4--19.6-second implementation and is far short of the
required 20% improvement. Generated C++ remained about 24.76 MB/255,342 lines, confirming that a
private producer plus two pass-through drivers merely moved the existing work rather than making
the hot graph smaller. The emitted transform and its permanent analyzer were therefore removed.

This result closes the local per-driver branching direction. A future performance design needs a
representation or optimizer that can remove dormant B-plane work without adding another process
and storage boundary; it must be reviewed separately before another emitted experiment.
