<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Process-Level Known-Value Fast Path Design

Status: read-only inventory completed and the narrow prototype rejected; no code-generation change
was made.

## Inventory Result

The measurement ran on the two-million-cycle Fastfwd source set with `--cc --stats`; it did not
compile the generated C++ or change emitted behavior.

- 800 roots were found, of which 799 contained four-state work.
- The source roots contained 9,308 four-state operations and lowered to 57,365 operations.
- Only 70 roots passed the frozen scalar/full-write eligibility boundary.
- Those roots contained 374 source operations and 3,145 lowered operations.
- Eligible lowered coverage was 5.5%, far below the 30% gate.
- The eligible guards required 313 32-bit words, about one guard word per ten eligible lowered
  operations.
- Rejections were dominated by fixed arrays/non-packed objects (692 roots), partial writes (634),
  and the corresponding conservative multi-writer classification (634). There were also 19 NBA
  and 10 known-input-to-X-risk roots.

The narrow dual-body prototype is therefore not implemented. This result also explains why the
late DFG experiment and scalar process experiment both miss Fastfwd: its hot work is organized as
array/select updates and many elaborated per-entry writers, not as a few independent scalar
processes.

Any successor must first model a scheduler-owned update region containing fixed-array and selected
writes without treating each selected assignment as an unrelated multi-writer. It must prove
per-element A/B ownership and NBA snapshot behavior on paper and in tests before another inventory.
Simply relaxing the current rejection flags would make the percentage larger without making the
transform correct.

## Decision

Keep the canonical A/B representation and the existing `V3Fourstate` semantic lowering. Do not
return to the former value/unknown/Z three-plane implementation, and do not introduce a dynamic
four-state runtime object in generated RTL hot paths.

The accepted implementation is functionally sound on the focused R0--R2 subset. Its remaining
Fastfwd problem is that a model whose B inputs stay zero still executes most of the expanded
B-plane equations. The late DFG inventory found only an 8.4% conservative reduction opportunity,
because process ownership, A/B pairing, NBA structure, and array updates have already been split by
that point. A useful guard therefore has to be placed before four-state lowering while preserving
the existing process as the scheduling unit.

## Proposed Shape

For a narrowly eligible source process, retain canonical A/B storage and emit two bodies under one
process-level guard:

```systemverilog
if (any_input_xz) begin
    // Existing complete and already tested V3Fourstate lowering.
end else begin
    // Original expression DAG evaluated on A values, followed by zero B writes.
end
```

This is a runtime specialization, not a proof that B storage is unnecessary. Persistent variables,
ports, traces, DPI/VPI objects, assertions, and scheduler triggers continue to observe both planes.

The fast body is not a second implementation of four-state operators. It is the original two-state
AST with four-state reads remapped to their A variables. It is legal only when the eligibility
analysis proves that known operands cannot create X or Z. The slow body remains the sole semantic
fallback for every other case.

## Pass Boundary

The relevant current order is:

1. width and assertion lowering;
2. `V3Begin`;
3. `V3Fourstate`;
4. `V3WidthCommit` and `V3Tristate`;
5. `V3Unknown`, inlining, `V3Inst`, and `V3Scope`;
6. scheduling, DFG optimization, and C++ emission.

Inventory and process selection belong at the start of `V3Fourstate`, immediately after
`FourstateLogicTypePropagator` has classified expressions. A future transform must create the guard
and both branches inside the original process before the pass discards the source four-state
variables. It must not reconstruct process ownership from late DFG components.

The implementation must use structured AST nodes. Raw C expressions, emitter-only shortcuts, and a
new public runtime ABI are excluded.

## Initial Eligibility Boundary

The first executable prototype, if the inventory passes, is deliberately limited to pure
combinational processes and continuous assignments with all of the following properties:

- all four-state outputs are full-variable assignments;
- every assigned four-state output has one writer in the candidate process;
- every read and written value is packed and statically sized;
- no task or function call, random operation, DPI/VPI access, display, coverage side effect,
  assertion action, force/release, timing control, event trigger, or process control;
- no dynamic or associative container, queue, class handle, string, real, or chandle;
- no partial, overlapping, dynamic, hierarchical, or multi-driver lvalue;
- no division, modulo, invalid-index possibility, strength resolution, pull device, or operation
  that can create X/Z from known inputs;
- no latch-like incomplete assignment in the initial prototype;
- no NBA in the initial prototype.

Initially allowed RHS operations are variable and known constant reads, fixed select, concatenation,
replication, extension/truncation, bitwise logic, reduction, add/subtract/multiply, fixed known-safe
shift, known-condition selection, and comparisons whose operands are known under the guard. Each
operator is admitted by an explicit whitelist; an unknown node rejects the process rather than being
assumed safe.

Sequential and NBA processes are a separate expansion stage. They are important to Fastfwd, but
their fast branch must prove full A/B RHS snapshot and commit ordering before eligibility is widened.

## Guard and State Rules

The guard is a balanced OR reduction of the valid bits of every externally supplied B-plane value
read by the candidate process. Padding bits above the HDL width are masked out. Compiler-generated
temporary names are not used to identify planes; the `AstVar::fourstateComplementp()` relationship
is the ownership source.

The following transitions are mandatory:

- known to known: execute only the fast body and clear every written B plane;
- known to X/Z: a B-only input change retriggers the process and executes the slow body;
- X/Z to known: the B change retriggers the process, the fast body recomputes A, and all written B
  planes are cleared in the same evaluation;
- X/Z to X/Z: execute the accepted slow body;
- known inputs capable of producing internal X: reject the process from the fast path.

The guard itself becomes part of the process read set. Later sensitivity and scheduling passes must
therefore see both A and B dependencies. No global or persistent `known_mode` flag is needed; such a
flag could become stale when a process is dormant.

## Fast-Body Construction

A future transform needs one owner object per eligible process containing:

- the original process body used to create the known specialization;
- the ordinary body consumed by existing four-state lowering;
- the exact set of external B reads;
- the exact set of full-variable A/B writes;
- a rejection reason when eligibility fails.

The known specialization clones the original body, remaps each four-state read to its split A
variable, marks the cloned expression nodes as hard two-state, and remaps each four-state write to
the A variable followed by a width-correct zero write to B. Two-state variables remain unchanged.
The clone must preserve source expression evaluation count and statement ordering.

This construction is not safe for arbitrary control flow. In the first prototype the candidate
must have complete assignments on every path, and the B-zero write must occur on the same path and
at the same point as its A write. Hoisting all B clears to the end would be wrong in the presence of
early exits, latches, or later reads.

The slow branch is generated by the existing `FourstateVisitor` without formula changes. The
prototype is rejected if the fast-path transform requires changing slow-path formulas.

## Read-Only Inventory

Before code generation changes, add temporary statistics that do not modify emitted AST or C++:

- number of `AstAlways` and continuous-assignment process roots;
- original four-state expression operations per root;
- roots accepted by the combinational whitelist;
- roots rejected by calls, timing/NBA, arrays, partial writes, multi-driver/hierarchical targets,
  unsafe-X-generating operations, or incomplete assignment;
- B input words required by each guard;
- estimated slow operations skipped and fast operations retained;
- concentration of estimated savings in the top ten roots.

Run the inventory on the focused truth-table tests, memory/event/net benchmarks, and Fastfwd. Remove
the measurement hooks after recording the result if the gate fails.

The inventory gate is intentionally strict:

- at least 30% of Fastfwd's measured expanded hot operations must lie in eligible roots;
- guard words must not approach the number of skipped operations;
- the estimate must include sequential/NBA rejection separately, so a combinational-only result is
  not presented as a whole-design estimate;
- no emitted AST, C++, executable checksum, or diagnostic may change.

This gate failed at 5.5%. The temporary compiler measurement hooks were removed after recording the
numbers. The next analysis must examine a larger process region or scheduler-owned NBA group, not
relax semantic exclusions without tests.

## Prototype Gates

If the inventory passes, accept an executable prototype only when all of these hold:

- exhaustive bitwise, conditional, equality, conversion, event, NBA, array, port, hierarchy,
  resolver, trace, DPI/VPI, readmem, and sampled-SVA focused suites remain green;
- known/X/Z/known mode-transition tests compare fast enabled and disabled builds at every step;
- a known divide-by-zero and invalid-select case is either computed exactly or demonstrably excluded;
- impure calls and partial writes are demonstrably excluded without changing evaluation count;
- Fastfwd B1 and B2 retain 2,856,675 outputs and checksum `fde89ba3ef948b85` for two million cycles;
- seven alternating warm samples show at least 20% B2 improvement and B2/B1 at or below 5x;
- hot generated source is at most 1.5x the accepted B2 baseline;
- C++ build time and peak RSS are at most 1.2x the accepted B2 baseline;
- the focused two-state regressions and final full regression have no new failure.

## Sequential/NBA Expansion Requirements

Only after the combinational prototype passes may clocked processes be considered. The guard is
evaluated when the process triggers. Each nonblocking assignment must snapshot the selected branch's
complete A/B RHS once, and the NBA commit must update both planes in standard order. Multiple NBAs
to the same variable, reset branches, and mixed blocking/NBA code require dedicated tests.

An asynchronous reset that is four-state, any delayed NBA, multiple-process writer, or variable
array index remains excluded from the first sequential expansion. The optimization must reuse the
existing scheduler and delayed-assignment machinery; it must not add a second event kernel.

## Rejected Shortcuts

- Statically deleting B because benchmark inputs happened to be known.
- Reusing the late DFG component guard that failed the 30% gate.
- Per-expression `if (xz)` branches, which already increased source and temporary count.
- Opaque packed helper calls that hide the expression DAG from DFG.
- A global known-mode bit that can become stale across dormant processes.
- Treating division by zero, invalid selection, or out-of-range access as two-state behavior.
- Enabling sequential, partial-write, and impure cases merely to improve the inventory percentage.
