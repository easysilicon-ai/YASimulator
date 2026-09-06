<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Four-state implementation status

## Current task

Task ID / state: P02 reproducible test and independent references / accepted; P09 equal-strength
multi-driver and simple inout / accepted; P10 observation and external interfaces / accepted;
P11 performance and final integration / validating

Parent / workspace: `a70be274f000ecb76fa7e8c61fa2e168c05c5866` plus preserved dirty changes

Locked upstream candidate: `b26c42a3aa7285a83d8a597bedbd497afeb2f989`

Semantics under test: canonical A/B representation (`0=00, 1=10, Z=01, X=11`) lowered
before legacy two-state optimization.

## Accepted evidence

- The P02 runner now implements the documented baseline, named-suite, two-state regression, and
  manifest benchmark interfaces. It records commands, seeds, durations, logs, first failing stage,
  and distinguishes semantic failure (exit 1), infrastructure failure (exit 2), performance-gate
  failure (exit 3), timeout, and signal crash. Empty suites cannot pass.
- The independent set-based Python reference enumerates all four unary inputs, 16 binary inputs,
  64 scalar condition combinations, 64 three-driver combinations, and 256 two-bit operand pairs
  per binary operation. Deliberate X-to-zero, Z-to-X, and B-only-transition faults each exit 1 and
  identify the first mismatch.
- The generated random numeric differential matrix passes 20 fixed seeds with 1,000 runtime
  expressions per seed. Its independent Python evaluator covers 1--257-bit packed values across
  bitwise operations, conditional merge, ordinary and case equality, add/subtract/multiply, and
  signed/unsigned relational operations. The generated source is 4.19 MB, builds in about eight
  seconds on the current host, executes 20,000 checks, and is removed by `--driver-clean`.
- Fixed external references pass the same supported subsets: `pyslang 11.0.0` `SVInt` checks the
  numeric tables, and Icarus Verilog 13.0 checks 404 scalar/vector/conditional/resolver entries.
  The reproducible baseline report is
  `fourstate/reports/a70be274f000ecb76fa7e8c61fa2e168c05c5866_dirty/20260905T230504Z/results.json`.
- Unified focused results are green: smoke 4/4, numeric 6/6, lowering 10/10, scheduling 4/4, nets
  5/5, observation 8/8, and negative 11/11. These suites account for 48 successful driver
  executions and no failures; a few foundational drivers intentionally occur in more than one
  suite. Successful drivers use `--driver-clean`, so validation does not retain new compiler object
  directories.
- A stale negative golden was corrected only after positive runtime proof. Static concatenated
  four-state output lvalues are covered by `t_sva_fourstate_ports`; hierarchical-reference
  multi-driver resolution now has a dedicated 0/1/X/Z test in `t_sva_fourstate_hier_ref`.
- `t_sva_fourstate_ports` passes with normal inlining and with `--fno-inline`.
- The port test covers two independent interface instances; each instance has a local and an
  external modport driver and observes known, X, conflict, and all-Z results without cross-instance
  contamination.
- The same test exhausts all 64 ordered combinations of three 4-state drivers and compares each
  result with an independent set-based reference.
- Eight adjacent two-state tristate/interface regressions pass: `t_interface_inout_tristate`,
  `t_tri_iface_port`, `t_tri_iface_semantics`, `t_tri_inout`, `t_tri_inout2`, `t_tri_various`,
  `t_tri_graph`, and `t_tri_select`.
- The interface fix routes both A/B planes through the existing per-instance contribution path and
  resolves the two planes jointly. It no longer relies on DFG opportunistically inlining a
  cross-scope driver expression.
- The P10 focused group is now the reproducible `observation` suite and passes 8/8:
  `t_fourstate_format`, `t_sva_fourstate_trace`,
  `t_sva_fourstate_trace_fst`, `t_sva_fourstate_readmem`, `t_sva_fourstate_top`,
  `t_sva_fourstate_top_unsup`, `t_sva_fourstate_dpi`, `t_sva_fourstate_vpi`, and
  `t_sva_fourstate_vpi_force`.
- VCD preserves scalar, narrow, and wide 0/1/X/Z values, including transitions that change only
  the B plane. FST produces the same signal values and transition times as the VCD oracle for the
  same scalar, 5-bit, and 65-bit workload. SAIF is not included in this acceptance.
- Four-state readmem/writemem uses paired A/B storage and passes 4-bit and 65-bit X/Z round trips.
  Ten adjacent legacy readmem positive and negative regressions also pass.
- Dynamic arrays, queues, and associative arrays preserve four-state elements through reads,
  writes, copies, mutation methods, task ports, and class members. A dedicated nested-container
  regression also passes queue-of-queue, dynamic-array-of-dynamic-array, and associative-array-of-
  associative-array storage. Container indices and payloads with side effects are evaluated once,
  then shared by the A/B lowering.
- The top-level C++ ABI passes scalar, 33-bit, 65-bit, and inout round trips. The original port name
  exposes A and the `__Vxz` suffix exposes B; writing a known value requires clearing B. Four-state
  top-level inouts require `--pins-inout-enables`, and omission is diagnosed instead of silently
  overwriting the external driver.
- Basic DPI and VPI A/B vector access, VPI force/release, and callbacks pass their focused tests.
- Four-state SVA user coverage remains enabled and passes the wide and dynamic focused tests.
  Automatic line coverage also passes its focused four-state test and adjacent ordinary line-
  coverage regressions. Toggle, expression, and FSM coverage remain rejected until each coverage
  model has an independent four-state oracle.
- Unvalidated four-state combinations with SAIF, SystemC output, and save/restore are rejected at
  option validation. Each rejection has an executable negative regression.
- Unequal-strength four-state multi-driver nets are rejected before the A/B drivers are merged.
  This closes a silent equal-strength fallback; the exhaustive equal-strength resolver test and
  adjacent two-state strength/tristate regressions still pass.
- `t_dist_warn_coverage` passes. Every user-facing four-state Unsupported diagnostic now has a
  real negative regression; an unreachable pin-direction branch is an internal assertion instead
  of an untestable user diagnostic.
- The P11 B3 X/Z-injected workload has a deterministic self-check and proves that both X and Z are
  injected and unknown bits reach the output. Across seven 40-million-cycle runs, its median was
  3.00 seconds versus 3.03 seconds for B2 known inputs (0.99x); relative to B1's 2.11-second median
  it is 1.42x. Input and X/Z masks are generated before the timed loop. B2 and B3 have the same
  368,168-byte executable.
- The P11 dormant-path comparison against a clean `a70be274f` B0 passes its gates. Across seven
  alternating 40-million-cycle runs, B1's median was 2.11 seconds versus B0's 2.12 seconds, with
  effectively identical retired instruction counts. B1 runtime RSS was 1.02x B0; one-shot build RSS
  was 1.09x and build time was 0.92x. The current tiny-model executable is 48,368 bytes larger than
  B0, while enabling four-state on the current tree adds only 80 bytes; representative designs are
  still needed to characterize fixed runtime-library versus generated-model size.
- The post-P11 focused four-state matrix passes 48/48 after the runtime-selection change. The
  matrix includes supported behavior,
  explicit unsupported diagnostics, VCD/FST, DPI/VPI, hierarchy, ports/inout, readmem, sampled SVA,
  class procedural assertions, and B1/B2/B3 correctness runs. This historical checkpoint predated
  the dynamic-container support recorded below.
- FST was revalidated on the current host after supplying Homebrew's LZ4 include and library
  search paths through `CXXFLAGS`/`LDFLAGS`; `t_sva_fourstate_trace_fst` passes. The earlier failure
  without those flags was a host build-configuration issue, not a four-state trace mismatch.
- That matrix found and fixed a non-inlined four-state function-return ABI bug: ordinary functions
  converted to A/B output helpers incorrectly retained the C-return marker on A, so class method
  declarations omitted A while call sites passed both planes. The marker is now retained only for
  the dedicated DPI return path; four-state and two-state class tests plus dynamic and DPI
  four-state tests pass.
- The P11 equal-strength multi-driver benchmark covers 8/32/128-bit buses with 1/2/4/16 drivers.
  Its normal regression uses an independent per-bit resolver oracle; its performance workload runs
  25 million evaluations. B1/B0 median time is 1.00x, B2/B0 is 2.96x, B3/B2 is 1.23x, and B2 RSS
  is 1.38x B0. The four-state executable is 1.046x B1 even though generated source is 7.59x.
- That benchmark found and fixed a temporary-lifetime error: continuous assignments incorrectly
  reused four-state temporaries that remain concurrently live. Procedural statements still reuse
  temporaries; continuous assignments now keep distinct storage. The project resolver oracle,
  exhaustive 64-combination port test, impure conditional, and dynamic conditional tests pass.
- A repeated cold-build check found that dormant assertion registry/process/VPI runtime made B1
  exceed the compile budget even with no assertion in the model. Runtime selection now follows
  actual generated `VlAssertionState` use through `VM_ASSERT` in GNU Make and CMake. Post-fix B1
  cold-build medians are 2.22 seconds and 264,421,376 B versus B0's 2.11 seconds and 256,049,152 B
  (+5.2%/+3.3%, both below 10%). Assertion selection, selective control, process kill, Assertion
  VPI, and both CMake selection states pass.
- The P11 fixed-memory checkpoint passes B1/B2/B3 correctness with independent A/B mirrors across
  16x8, 256x32, 1024x65, and 4096x257 memories. It found and fixed a post-widthing AST bug where
  generated array/select bounds comparisons had mismatched operand widths and triggered a DFG
  internal error. Dynamic select, unpacked array, wildcard, case, and wide four-state regressions
  pass with the fix.
- Across seven alternating 40-million-cycle fixed-memory runs, B0/B1/B2/B3 medians are
  2.07/2.08/2.86/2.84 seconds. B2/B1 is 1.38x, B2 RSS is 1.17x, generated model source is 1.29x,
  and the four-state executable is only 256 bytes larger than B1. B1/B0 retired instructions are
  unchanged.
- The P11 event-network checkpoint covers 64 scalar posedge/negedge/change processes, eight derived
  clocks, NBA state, and periodic asynchronous reset. Its normal B1/B2/B3 regressions compare each
  event and counter against an independent edge-table reference; B3 covers all 16 state-transition
  pairs. Seven-run B0/B1/B2/B3 medians are 1.97/1.97/2.67/2.89 seconds. B2/B1 is 1.36x and B2 RSS
  is 1.03x; B3/B2 is 1.08x.
- The first Fastfwd representative-design run is functionally correct for two million cycles.
  B1 and B2 both produce 2,856,675 outputs with checksum `fde89ba3ef948b85`; B2 reports no unknown
  backpressure or output-valid bits. A dedicated cross-CFunc regression now protects the bug found
  during this run: local substitution must not delete a module-scope statement-temporary producer
  merely because its consumer is scheduled into another generated C++ function.
- Three independently checked plane-expression reductions are retained: the AND unknown-plane
  identity, an OR known-value guard around its unknown-plane expression, and an exhaustive
  16-combination two-driver resolver reduction. Together they reduce Fastfwd B2 from roughly
  24--27 seconds to about 19.4--19.6 seconds on the current host, without changing its checksum.
- Fastfwd profiling rules out two tempting explanations. B1 and B2 execute exactly the same number
  of evaluation and scheduler-region iterations, and an explicit `--no-assert` B2 build improves
  runtime by only about 4%. The remaining cost is generated hot-path work: non-slow C++ source grows
  from about 21,989 to 130,458 lines, assignment-like statements from about 6,514 to 65,351, and
  four-state temporary occurrences to about 64,697.
- Two generic substitution experiments were rejected and reverted. Direct multi-driver RHS folding
  increased generated source to about 40 MB and slowed the model. Allowing substitution of selected
  four-state temporaries first exposed an unsafe temporary-pool lifetime interaction; after that was
  corrected it remained slower and generated more code. This establishes that generic expression
  substitution is not the next Fastfwd optimization path.
- Two known-value branching prototypes were also rejected and reverted. A conservative
  post-scheduling leaf-function fast path could not see through the already materialized B-plane
  temporaries and produced no useful reduction. Sharing an `any_xz` guard across each bitwise AND/OR
  improved the 20,000-cycle Fastfwd probe by only about 12%, while increasing hot generated source
  from about 130,458 to 176,819 lines and four-state temporary occurrences from about 64,697 to
  97,419. Neither approach meets the performance gate or the code-size objective.
- An early two-output pair-helper prototype was also rejected and reverted. Although focused
  semantics passed and one small generated model shrank, the helper materialized both planes of
  every subexpression before DFG. On Fastfwd it increased hot source to about 147,332 lines,
  temporary occurrences to about 111,233, and the 20,000-cycle probe to 0.25--0.26 seconds versus
  the accepted baseline's roughly 0.23 seconds. A pair abstraction is useful only if it preserves
  the expression DAG; lowering it immediately to two output statements defeats that purpose.
- A packed scalar pair-island prototype was rejected and reverted under its predeclared gate. It
  preserved the checksum but encoded the island as DFG-opaque `AstCExpr` helpers. Fastfwd hot source
  grew to about 149,427 lines, ordinary four-state temporary occurrences grew to about 84,112 plus
  16,050 packed-pair occurrences, and the 20,000-cycle CPU time regressed to 0.275 seconds. The
  detailed boundary and result are recorded in `fourstate/plan/PACKED_PAIR_FASTPATH.md`.
- A second packed-pair prototype used only DFG-visible standard AST nodes and passed exhaustive
  bitwise truth tables plus the focused four-state matrix. It modestly reduced hot generated source
  and temporary counts, but alternating two-million-cycle Fastfwd runs gave a 19.70-second candidate
  median versus a 19.01-second baseline median (about 3.6% slower). The apparent 20,000-cycle
  improvement was not sustained, so this prototype was also reverted rather than retaining
  complexity without a runtime benefit.
- A read-only Stage A audit rejected the late guarded-DFG direction before code emission. Fastfwd
  had 31,639 operations in components with boundary X/Z masks; conservative zero specialization
  left 28,973, only an 8.4% estimated reduction versus the frozen 30% gate. Although 144 components
  met the original narrow eligibility rules, they contained no operation vertices; the main useful
  component was wide, unsafe/dynamic, non-packed, and alone held 31,555 operations. The analyzer
  also disproved the assumption that complete A/B pairs remain colocated after DFG splitting.
  Measurement-only compiler hooks were removed after recording the result.
- A second read-only inventory rejected the narrowly eligible pre-lowering process fast path before
  code emission. Fastfwd has 799 four-state roots and 57,365 lowered operations, but only 70 roots
  and 3,145 operations (5.5%) pass the pure packed/full-variable-write boundary; their guards need
  313 words. Fixed arrays/non-packed objects rejected 692 roots, while selected partial writes and
  their conservative multi-writer classification rejected 634. The temporary measurement hooks
  were removed. A viable successor must reason about scheduler-owned fixed-array/select update
  regions and NBA snapshots; merely relaxing rejection flags is not a correct optimization.
- A narrowly correct exact-cover selected continuous-driver prototype was also rejected before a
  long benchmark. It passed focused 0/1/X/Z, overlap, gap, and whole-net conflict checks and found
  68 eligible Fastfwd assignments, but persistent driver identities fell only 11.6% and hot source
  only 3.7%, missing the frozen 50%/20% structural gate. The implementation and dedicated statistic
  test were reverted; the measurement is retained in
  `fourstate/plan/DISJOINT_PACKED_DRIVER_DESIGN.md`.
- Direct sampling of the locked two-million-cycle models attributes 93.7% of B2 samples to twelve
  generated NBA functions: about 66% in combinational functions and 27% in sequential functions.
  Hot C++ grows from 21,843 lines/2.84 MB in B1 to 134,078 lines/13.27 MB in B2, root-header
  variables from 1,263 to 8,314, and the executable from about 667 KiB to 3.2 MiB.  This establishes
  distributed statement-graph expansion as the dominant remaining cost.  The complete profile and
  next experiment gates are in `fourstate/plan/FASTFWD_HOT_REGION_PROFILE.md`.
- The follow-up measurement-only fixed-array/select inventory passes its discovery gates.  Of 2,514
  four-state continuous-assignment roots, 2,510 are pure, statically selected, known-input-safe
  candidates.  They contain 28,203 lowered operations, about 49.2% of the earlier 57,365-operation
  whole-design count.  Per-module external dependency deduplication reduces their guard estimate
  from 6,350 to 2,608 words, or about 9.2% of eligible slow-path work.  The temporary compiler
  statistics hooks were removed after recording these results.
- The exact-access follow-up retained 721/721 module-template continuous roots containing 16,137
  source operations, with no writer, aggregate-coverage, or SCC rejection.  Its first emitted form
  was nevertheless rejected and reverted: combining connected roots into large guarded processes
  preserved the two-million-cycle checksum but took 47.43 seconds versus the accepted roughly
  19.5-second B2 result.  The build itself remained about nine seconds, so the regression is
  attributable to runtime scheduling/code locality rather than C++ build cost.  Details are in
  `fourstate/plan/CONTINUOUS_REGION_KNOWN_FASTPATH_DESIGN.md`.
- A subsequent one-line cross-plane AND-result materialization passed the truth-table regression
  but produced no sustained long-run improvement (19.41 seconds, within the accepted 19.0--19.6
  second range) and was reverted.  The apparent short-run gain compared an `-O3` candidate with an
  `-Os` baseline and is not accepted evidence.
- A per-continuous-driver private producer prototype preserved the original A/B continuous driver
  and resolver ownership and passed focused semantics plus the exact two-million-cycle Fastfwd
  checksum. Its Stage A audit covered 98.8% of source expression operations, but the emitted model
  still contained about 24.76 MB/255,342 lines of generated C++ and ran in 20.00 seconds. This is no
  improvement over the accepted 19.4--19.6-second range, so both the transform and its permanent
  analyzer were reverted. Details are in
  `fourstate/plan/CONTINUOUS_DRIVER_PRODUCER_FASTPATH_DESIGN.md`.
- Dynamic four-state containers now use parallel A/B containers while preserving the existing
  two-state runtime implementations. Queue, dynamic-array, and associative-array element reads,
  writes, mutation methods, copies, task ports, class members, unknown indices/keys, associative
  defaults, and packed aggregate elements pass their focused runtime tests. Non-pure integer,
  string, and four-state keys/indices are snapshotted before plane splitting, so their functions
  execute exactly once; a non-pure four-state payload is likewise evaluated once.
- Nested dynamic containers required one additional dtype correction: an element method returning
  another container must return that container's two-state plane dtype, not the original four-state
  dtype. The focused lowering suite now passes 6/6, including automatic line coverage and nested
  queue, dynamic-array, and associative-array storage. Its report is
  `fourstate/reports/a70be274f000ecb76fa7e8c61fa2e168c05c5866_dirty/20260906T050830983981Z/results.json`.
- The post-container non-performance four-state group passes 24/24, the four-state negative group
  passes 7/7, all 12 focused performance/correctness drivers pass, and 52 adjacent ordinary
  associative-array, dynamic-array, queue, NBA, stream, and readmem regressions pass.

## Remaining scope

- Unequal drive strength, tran/rtran, MOS, trireg, UDP, SDF/specify, SystemC, save/restore, SAIF,
  and automatic toggle/expression/FSM four-state coverage combinations are not part of the
  accepted R2 whitelist. Automatic line coverage is supported.
- The complete two-state regression passed after the latest changes: 6948 passed, 0 failed, and
  148 skipped in 65 minutes 53 seconds. The focused four-state matrix passes, while the
  representative P11 measurements remain.
- Fastfwd currently fails the frozen R2 single-workload performance gate. Its known-value B2 model
  is about 7.8x slower than B1 with `-O3`, exceeding the plan's 5x single-case threshold. Correctness
  is accepted for this checkpoint; representative-design performance is not.
- The P11 B0/B1/B2/B3 checkpoint is recorded in `fourstate/bench/P11_KNOWN_VALUE_RESULTS.md`. On a
  257-bit pipeline/memory workload, B2 has 1.44x median simulation time, 1.90x generated model
  source, an 80-byte final executable increase, and no measurable runtime RSS increase. B3 raises
  no additional simulation cost in this workload. This is within the initial single-workload R2
  budget but does not complete the required benchmark matrix.

## Next experiment

Do not retry connected-region emission, per-driver private producers, or simple cross-plane
temporary materialization. Local known-input branches have now either enlarged scheduler regions,
added a storage/process boundary, or failed to shrink hot work. Move to a separately reviewed
whole-model two-state specialization/deoptimization design or improve the A/B representation in a
DFG-visible way rather than accumulating more local branches. Sequential/NBA specialization still
requires complete A/B snapshot semantics.
Performance is not accepted until Fastfwd meets the frozen gate or the owner explicitly changes it.
