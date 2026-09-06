<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# DFG-Level Known-Value Fast Path Design

Status: Stage A measured and rejected; no guarded DFG emission was implemented.

## Problem Statement

The accepted A/B lowering is functionally correct on Fastfwd, but its known-value B2 model is about
7.8 times slower than B1. Profiling shows equal scheduler/evaluation counts and only a small change
when assertions are disabled. The dominant cost is the generated combinational and sequential A/B
work itself.

Several local representations have already failed measured gates:

- generic substitution expanded expressions or violated temporary ownership;
- per-node known-value branches increased code size and temporary count;
- early two-output helpers materialized both planes before DFG;
- opaque packed helpers hid the graph from DFG;
- a standard-AST packed pair reduced source size but was about 3.6% slower in alternating long runs.

The next implementation must skip a useful amount of B-plane work at runtime. Merely moving the
same formulas into a different temporary representation is not sufficient.

## Stage A Result

The read-only analyzer was run on the Fastfwd representative model after the second DFG CSE pass.
It changed neither the optimized graph nor generated C++.

- 560 acyclic components were inspected; 203 had boundary X/Z-mask inputs.
- Those components contained 31,639 operations. Conservative zero-specialization left 28,973,
  an estimated reduction of only 2,666 operations, or 8.4%.
- 144 components met the original packed, at-most-64-bit eligibility rules, but they contained no
  operation vertices. All useful work was in the 59 rejected components: 56 contained values wider
  than 64 bits, nine contained unsafe/dynamic selection, and nine contained non-packed data. A
  component can contribute to more than one rejection count.
- The main component alone contained 31,555 operations and 1,189 boundary mask words. This means a
  single region guard would itself be expensive and the proposed component granularity is too
  coarse for this design.
- Only one component contained complete A/B pairs. Most planes had already separated into different
  DFG components, so requiring a complete pair at this stage was also the wrong ownership test.

The 8.4% conservative estimate is below the predeclared 30% Stage A gate. Stage B is therefore not
implemented. This is not a semantic failure of the accepted A/B model; it is evidence that a late
combinational DFG guard cannot address Fastfwd's dominant sequential, NBA, array, and wide-logic
costs.

## Constraints

1. Persistent variables, ports, traces, DPI/VPI objects, and assertion samples keep the canonical
   two-plane A/B representation.
2. The normal two-state path is unchanged when `--fourstate` is off.
3. Each source expression keeps its SystemVerilog evaluation count and side-effect ordering.
4. The fast path is selected only by runtime X/Z masks; it never statically deletes a B plane merely
   because a benchmark currently observes zero.
5. Known inputs do not imply known outputs. Division by zero, invalid selects, and similar operations
   may generate X from known operands and must remain correct.
6. Slow-path behavior remains the accepted A/B implementation and is the semantic fallback.
7. A failed performance experiment is fully removable and must not leave a new runtime ABI.

## Rejected Architectural Directions

### Four-state-qualified `DfgDataType`

Making the whole existing DFG understand four-state values would require auditing every constant
fold, identity, comparison, select, and peephole rule. That creates a second semantic implementation
of most operators and violates the plan's preference for concentrated four-state lowering. It is not
the first implementation path.

### Generic multi-output DFG vertices

The current DFG contract gives every vertex one data type and one result. Adding arbitrary
multi-output vertices would affect edges, CSE, caches, cycle breaking, graph splitting,
regularization, DFG-to-AST conversion, and type checking. A special paired vertex still provides no
speedup unless its outputs remain under a runtime guard. Multi-output infrastructure is therefore
not justified before the guarded-region experiment proves value.

### Packed `2*width` pair values

Both opaque and standard-AST versions were measured. The opaque version blocked optimization; the
standard version reached DFG but did not improve steady-state runtime. This representation is closed
unless new evidence identifies a different operation that DFG can eliminate.

## Evaluated Architecture: Guarded DFG Region

Keep the existing single-output DFG and its ordinary two-state vertices. Add a four-state-specific
analysis immediately after the second CSE pass, while each acyclic connected component is still
separate and before regularization materializes shared expressions.

The analysis must use explicit X/Z-mask metadata rather than matching generated names. During Stage
A it was also found that hierarchy-created cell temporaries did not inherit the existing mask flag;
the measurement prototype propagated that metadata. As the guarded DFG prototype was rejected, the
analysis and its measurement-only metadata propagation were removed from compiler code rather than
left as an untested production path.

For one candidate component:

1. Identify boundary X/Z inputs: complement variables read by the component whose drivers are not
   part of the component.
2. Clone the component for analysis and replace only those boundary X/Z inputs with width-correct
   zero constants.
3. Run the existing DFG constant, peephole, CSE, and unused-node passes on the clone.
4. Preserve any output X/Z logic which remains after substitution. Boundary masks being zero does
   not imply output masks are zero: division by zero and invalid selects can create X from known
   operands. Requiring zero outputs would be safe but needlessly reject correct specializations.
5. Build one balanced `any_xz` reduction over the original boundary complement inputs.
6. Preserve two graphs: the accepted slow graph and the zero-specialized fast graph. The fast graph
   computes all remaining A and B outputs; it assigns zero only where optimization proves zero.
7. Emit the two graphs as one guarded combinational region, not as independent conditional
   expressions:

   ```systemverilog
   if (any_xz) begin
     // Existing complete A/B equations.
   end else begin
    // Zero-specialized A/B equations, including known-input-to-X behavior.
   end
   ```

The guarded region is required because ordinary DFG regularization may hoist a shared slow-branch
temporary ahead of a ternary expression, defeating lazy evaluation. Both branches must own their
branch-local temporaries and write the same complete output set.

## Initial Eligibility Boundary

The first prototype is deliberately narrow:

- acyclic combinational component only;
- packed scalar variables only, widths 1 through 64;
- no partial/splice outputs, unpacked arrays, external writes, force/release, timing, NBA, or
  impure nodes;
- every externally observed output has the same complete assignment set in both branches;
- any fast-branch B output not proven constant zero remains explicitly computed;
- one guarded region may contain ordinary two-state inputs and outputs, but only four-state paired
  outputs are rewritten in the first prototype.

Unsupported components remain byte-for-byte on the existing path. This is an optimization
eligibility decision, not a user diagnostic.

## Implementation Stages

### Stage A: read-only discovery

Add a dedicated analysis with statistics only:

- acyclic components inspected;
- components containing boundary X/Z masks and, separately, complete A/B pairs;
- boundary X/Z input words;
- estimated slow and fast operation counts;
- rejection counts by reason.

Run it on the focused bitwise tests and Fastfwd. No generated AST or C++ may change in this stage.
If the estimated known-path operation reduction is below 30% on Fastfwd, stop before implementing
guarded emission.

### Stage B: one-process prototype -- not entered

Implement guarded emission only for a component originating from one pure `always_comb` or
continuous-assignment region with complete scalar outputs. Use a new dedicated IR container or a
DFG-to-AST branch-emission API; do not encode statements as raw C text.

The implementation has an internal disable switch so A/B builds can be produced from one compiler.
Count accepted regions and emitted fast/slow operations with deterministic statistics.

### Stage C: controlled expansion

Only after Stage B passes all gates, consider multiple output pairs, widths above 64, or connected
components synthesized from several pure combinational processes. Sequential/NBA logic is a
separate task because its snapshot and scheduling semantics are different.

## Required Correctness Tests

1. Exhaustive one-bit `&`, `|`, `^`, and `~` truth tables and runtime 7/31/32-bit nested vectors.
2. Known inputs that produce X: divide/modulo by zero, invalid dynamic select, and unknown conditional
   merge. These must either use a correct fast graph or be rejected from the optimization.
3. A-only and B-only input changes both trigger recomputation.
4. A component begins known, receives X and Z, then returns to known; outputs must match the slow
   path at every transition.
5. Impure functions and expression statements are excluded without changing call count.
6. Cross-CFunc storage and module-scope temporary ownership remain correct.
7. Existing case/equality, wide, ports, dynamic fixed-container, unpacked-array, trace, DPI/VPI,
   event, NBA, multi-driver, and sampled-SVA focused regressions pass.
8. Build both enabled and disabled prototypes and compare checksums on B1/B2/B3 workloads.

## Frozen Prototype Gates

Before accepting Stage B:

- zero semantic mismatches in the required focused matrix;
- no generated C++ build failure, internal error, or new user diagnostic;
- at least 20% Fastfwd B2 simulation-time improvement in seven alternating warm runs;
- final Fastfwd B2/B1 ratio at or below 5x, or the optimization remains an intermediate result and
  is not called performance-complete;
- generated model source no more than 1.5x the accepted B2 baseline;
- C++ build time and peak build RSS no more than 1.2x the accepted B2 baseline;
- B3 runtime no more than 1.5x the accepted slow-path B3 result.

Use a workload sized to roughly 2--10 seconds per sample, report every sample and median, and reject
the prototype when run-order noise exceeds the claimed gain.

## Expected Source Changes

Stage A should be isolated to new `V3DfgFourstate*` analysis files, a small declaration in
`V3DfgPasses.h`, one call site in `V3DfgOptimizer.cpp`, build lists, statistics context, and focused
tests. Stage B may additionally touch DFG-to-AST conversion and add a structured AST container if
needed. It must not change the runtime library or public A/B ABI.

The exact file list is a design estimate. Source inspection and the Stage A data decide whether
Stage B is justified; this document is not authorization to force the implementation through a
failed measurement gate.

## Next Architectural Direction

If Fastfwd's 5x gate remains mandatory, the next design checkpoint must move the known-value guard
ahead of four-state lowering and preserve process/scheduler ownership. A candidate would retain the
canonical A/B storage ABI but emit, for a narrowly eligible pure process, both the original
two-state body and the accepted A/B body under one region-level mask guard. This is materially
different from the rejected DFG prototype:

- it can skip combinational, sequential, NBA, and array B-plane work together;
- it must snapshot and assign the same state in both branches, so switching between known and X/Z
  modes cannot expose stale masks;
- processes capable of creating X from known operands need an exact specialized path or exclusion;
- code-size, build-RSS, trigger, side-effect, and scheduling risks must be estimated on paper before
  implementation.

No such pre-lowering dual-body prototype is authorized by this result alone. Its first step is a
process-level eligibility and cost inventory, again with no generated-code changes.
