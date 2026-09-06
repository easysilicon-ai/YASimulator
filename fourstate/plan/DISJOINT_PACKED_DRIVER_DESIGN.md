<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Disjoint Packed Continuous Driver Design

Status: prototype measured and rejected; implementation and dedicated test were reverted.

## Result

The prototype implemented exactly the eligibility rules below and passed a focused functional
test covering 30 optimized descending/ascending-range assignments plus overlap, gap, and
whole-net conflict fallbacks. On Fastfwd it found 68 eligible assignments, but reduced persistent
`__VfourstateDriver` identities only from 199 to 176 (11.6%), hot generated source from 134,077 to
129,066 lines (3.7%), and ordinary four-state temporary occurrences from 36,060 to 32,886.

This missed both frozen structural gates: driver identities did not fall by 50% and hot source did
not fall by 20%. The candidate was therefore rejected before a long simulation benchmark. The
compiler implementation, statistic, and dedicated regression were removed; the accepted A/B
lowering is unchanged. The experiment shows that exact-cover selected continuous nets are real
but secondary bloat, not the dominant cause of Fastfwd's known-input slowdown.

## Problem

`V3Fourstate` currently lifts every constant packed selection on the left-hand side of a
continuous assignment to the complete packed net.  Bits outside the selection are represented as
Z in the B plane.  This is required when selections overlap, leave undriven holes, or interact with
another whole-net driver, because those cases need electrical resolution.

The same lowering is unnecessarily expensive when all continuous assignments to a packed net are
constant, mutually disjoint selections whose union covers every bit exactly once.  Such a net has
one driver per bit.  Lifting the selections converts it into many apparent whole-net drivers, and
`V3Tristate` then materializes and resolves them.  A generated 12-bit priority mask in Fastfwd, for
example, becomes twelve complete A/B drivers and a twelve-input four-state resolver even though
the source has exactly one assignment to each bit.

The accepted Fastfwd B2 model contains 199 persistent `__VfourstateDriver` identities.  Of these,
180 are in `ff_issq`, whose `MASKHIGHBITS` instances use the exact full-cover pattern.  The general
resolver also replicates these identities through generated temporary expressions, so their cost
is substantially larger than the storage count alone suggests.

## Allowed Transformation

For an eligible net, retain each constant `AstSel` on both generated planes:

```systemverilog
assign out[i] = value_i;       // A plane
assign out__Vxz[i] = xz_i;     // B plane
```

Do not lift either assignment to the full packed net and do not insert a resolver.  This preserves
the canonical A/B representation and changes only compile-time driver normalization.

Eligibility is deliberately narrow:

1. The root is a local packed net or output net, not an inout, variable, triand, trior, strength
   net, unpacked array element, member selection, or hierarchical reference.
2. Every continuous assignment that writes the root has an `AstSel` LHS with a constant in-range
   index and no timing control or strength specification.
3. The selected intervals are pairwise disjoint.
4. Their union is exactly `[0, root_width)`.  A hole is not eligible because an undriven four-state
   net bit must remain Z, not the default zero of an unassigned B-plane bit.
5. A whole-net, concatenated, dynamic, or otherwise unclassified write blocks the complete root.

The test is made on the original typed AST before any selected driver is lifted.  It is based on
the resolved `AstVar` identity and numeric intervals, never source names.  The selected assignments
are merely marked for the existing lowering visitor; all other assignments retain the existing
slow, already-tested resolver path.

## Semantic Boundaries

- X and Z on the RHS remain exact because normal `V3Fourstate` expression lowering still computes
  both planes.
- Source evaluation and scheduling do not change: each continuous assignment remains a separate
  `AstAssignW` on both planes.
- There is no changed multi-driver behavior inside an eligible root because the interval proof
  establishes one source driver for every bit.
- Overlaps, gaps, whole-net plus selected drivers, variable selections, delayed assignments,
  strengths, inouts, unpacked arrays, and hierarchical writes remain on the resolver path.
- The optimization is independent of Fastfwd identifiers and widths.

## Required Tests

The focused regression must cover:

- a non-word-aligned exact cover with runtime-varying 0/1/X/Z values;
- ascending source ranges and non-zero declared bounds;
- overlap producing X, proving the resolver fallback remains active;
- a gap producing Z, proving an incomplete cover is not optimized;
- a whole-net plus selected driver conflict;
- generated code evidence that the exact-cover DUT has no materialized four-state driver, while
  fallback controls still do.

## Acceptance Gates

The candidate would have been kept only if all of the following held:

1. The focused test fails without the optimization's structural check and passes with it.
2. Existing smoke, lowering, nets, scheduling, and negative suites remain green.
3. Fastfwd produces the locked two-million-cycle result: 2,856,675 outputs, checksum
   `fde89ba3ef948b85`, and no unknown backpressure/output-valid result.
4. Fastfwd persistent `__VfourstateDriver` identities fall by at least 50% or hot generated source
   falls by at least 20%.
5. Alternating two-million-cycle B1/B2 measurements improve B2 by at least 10% without slowing B1
   by more than 2%.  Failure causes a full revert of the candidate implementation.

This optimization is evaluated before any scheduler-owned array/NBA fast path.  If it removes the
dominant apparent multi-driver expansion, the broader and riskier update-region proposal may no
longer be necessary.
