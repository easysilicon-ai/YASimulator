<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# SystemVerilog Assertions Support Plan

This file is the development ledger for extending Verilator's SVA support. It
tracks implementation status and verification evidence; it is not a claim of
full IEEE 1800 conformance.

Status values:

- `Done`: implemented and covered by a passing targeted regression.
- `In progress`: implementation exists but semantic or regression work remains.
- `Open`: not implemented yet.
- `Blocked`: an external dependency or unresolved design decision prevents work.

## Architecture

The implementation is deliberately hybrid:

- Payload-free, single-clock properties use the compile-time static NFA in
  `src/V3AssertNfa.cpp`. This keeps generated code compact and fast.
- Constructs that require attempt identity, per-attempt local state, or
  end-of-simulation liveness use the process-based `AstPExpr` path in
  `src/V3AssertPre.cpp`.
- RTL scheduling remains on the static `V3Order`/`V3Sched` path. SVA support
  must not turn the whole model into a dynamic event interpreter.

Every feature must preserve independent overlapping attempts. A single bit that
means "some attempt is active" is insufficient whenever attempts carry local
values or can complete with different outcomes.

## Development priority

Work is ordered by expected use in real verification environments, not by clause
number. Existing supported behavior remains regression-gated, but uncommon
generalizations do not block the higher-value work ahead of them:

1. Complete common single-clock semantics: overlapping attempt identity,
   per-attempt locals and match items, implication/repetition endpoint
   multiplicity, `disable iff`, abort controls, and strong end-of-simulation
   outcomes.
1. Close common sampled-value and four-state behavior, then validate the exact
   assertion and cover constructs used by the downloaded RTL/UVM projects.
1. Finish less common property composition, procedural activation, recursive
   forms, `expect`, and external assertion APIs where project or differential
   tests demonstrate demand.
1. General nonlinear multi-clock composition comes late. The already-supported
   linear `##0`/`##1` clock handoffs and destination-clock sampling remain
   mandatory regressions, but arbitrary clock flow through nonlinear operands
   is not a near-term blocker.
1. Remaining sequence endpoint-method generalization comes last. Existing
   `.triggered`/`.matched` behavior remains tested; nonlinear/multi-clock method
   composition and uncommon activation contexts are deferred until the more
   widely used semantics above are complete.

## Stage 1: static single-clock foundation

| Item | Status | Evidence / notes |
|---|---|---|
| Static NFA lowering for delays, implication, repetition, and composition | Done | Existing `t_property_nfa_*` regressions |
| Per-thread match/fail accounting | Done | `t_property_nfa_counts` |
| Property-local fixed-delay capture | Done | `t_property_local_var_delay` |
| `nexttime` and `s_nexttime`, including end-of-simulation strength | Done | Static and process-backed direct implication consequences preserve alignment, per-attempt antecedent payload, cancellation, cover, and strong/weak EOS multiplicity; `t_property_nexttime`, `t_property_nexttime_eos`, `t_property_nexttime_payload` |
| Gated and explicitly clocked `$past` | Done | Per-call gated history advances only on enabled samples; `t_sva_ieee_a_local_formal` |
| Time-zero assertion/event scheduling integration | Done | Targeted timing/event regressions and prior full regression |

## Stage 2: complete complex single-clock semantics

Priority rule: finish common single-clock assertion semantics and the shapes
used by the downloaded RTL/UVM projects before long-tail language combinations.
During development, keep not-yet-lowered legal shapes on explicit, tested
`Unsupported` diagnostics rather than silently approximating them. Those
diagnostics are interim containment, not the completion state: legal IEEE
forms in the Stage 2/3 scope must ultimately execute with the specified
semantics.

| Item | Status | Implementation / acceptance criteria |
|---|---|---|
| `property` and `sequence` formal arguments | Done | Typed formals, constant default actuals, root-aware substitution, recursive top-level property expansion, and per-attempt sequence `local input` capture are executable. Untyped formals retain a declaration template and are specialized independently at each call site, including nested property/sequence forwarding and scalar, packed, aggregate, interface-parameterized, and `$bits`-dependent actuals; `t_property_arg_type`, `t_property_untyped_unsup`, `t_sva_ieee_a_local_formal` |
| Recursive properties | In progress | Compile-time-terminating recursion with a local depth formal is expanded into serial per-attempt continuations; depth 0/1/2 completion timing and the 16.12.17 positive-time, `disable iff`, `not`, and `strong` restrictions are checked. General data-dependent or mutual recursion remains open |
| Bounded `eventually` / `s_eventually` | In progress | Finite boolean windows use the static NFA; fixed/ranged linear bodies, finite repetition, sequence `or`, and unbounded windows use process-keyed attempts. Per-realization start-window gates, exhaustion, strong/weak EOS, and sampled `disable iff` cancellation pass executable tests. Eventually/until operands may participate at arbitrary depth in supported process-owned property `and`, `or`, `implies`, and `iff` trees |
| Property binary connectives | In progress | Boolean truth-table forms and process-owned temporal `and`, `or`, `implies`, and `iff` are supported. Operands may recursively combine bounded/unbounded `eventually`, direct `until` variants, immediate Boolean outcomes, and property `not`; the non-liveness backend also accepts the documented fixed-linear and single-outcome implication/followed-by forms in all four connectives. Independently disabled named-property operands may contribute one fixed or finite-range outcome while retaining per-attempt locals and cancellation. `and`/`or` short-circuit on the first decisive operand outcome while `implies`/`iff` retain their distinct truth tables; sequence-only `and`/`or` remain on the endpoint-producing backend. Each outer attempt owns one outcome tree whose child nodes propagate ordinary short-circuit results and whose recursive EOS fold publishes only the root action. Reentrant procedural assertions, overlapping source clocks, same-tick completion, pass/fail/cover actions, mixed strong/weak EOS, nested negation, asynchronous `disable iff`, and `$assertkill` are executable. The liveness backend preserves exact Assertion VPI root-attempt identity through ordinary completion and EOS; exact internal step identity and general multi-endpoint nonlinear operands remain open. |
| Abort properties around dynamic attempts | In progress | `accept_on`, `reject_on`, `sync_accept_on`, and `sync_reject_on` wrap process-backed fixed-linear sequences/booleans, finite multi-cycle repetition properties, and simple implications. Asynchronous between-clock resolution, synchronous clock-only resolution, same-tick abort precedence, independent overlapping outcomes, `disable iff` cancellation, and suppression of the losing coroutine are executable. A fired abort is vacuous per IEEE 1800-2023 16.14.8; non-aborted outcomes retain the underlying classification, and `not` flips truth while preserving vacuity. General abort placement inside arbitrary nonlinear property composition remains open |
| Dynamic attempt payload | In progress | Fixed-linear property/sequence locals, nested named-sequence calls, nested property call sites with fixed or finite-ranged single outcomes or finite endpoint-expanded sequence-`or` and finite/unbounded ranged-antecedent multi-outcomes, finite fixed-linear/finitely expanded/direct-unbounded-range sequence-`or` branches, finite sequence-`and` operand endpoints, finite-window `within` placements, finite common-window `intersect` branches, branch-local match items, bounded repetition, direct implication consequences using finite Boolean `always[m:n]`/`s_always[m:n]` or `nexttime[n]`/`s_nexttime[n]`, and unbounded-upper repetition used by an existential implication consequent preserve independent finite endpoint paths. Property `if`/`case` may select those finite nonlinear sequence-`or`/`and`/`intersect`/`within`/repetition bodies at the attempt root or below a fixed-linear implication continuation; selected branches keep automatic locals and exact pass/fail/cover outcomes independent of the directive's action-clause shape. Direct finite/unbounded ranged antecedents clone prefix payload into one automatic frame per candidate endpoint before ordered endpoint match items and fixed-linear consequents. Direct exact, finite-ranged, and unbounded consecutive/goto/nonconsecutive antecedents also clone match-item payload at every endpoint before starting a fixed-linear consequent. Finite repetition and unbounded repetition of a fixed-linear multi-cycle operand use process-owned endpoint producers for direct properties, implication antecedents/consequents, and cover sequences; overlapping property-local payload attempts and every unbounded antecedent/cover endpoint are checked independently. A queue-backed token producer preserves all endpoints and payload for unbounded repetition of a finite variable-endpoint operand. Finite recursively nested `and`/`intersect` trees are evaluated into explicit endpoint tokens; source match items execute once per leaf realization while every composite endpoint retains its participant identity and local source. General unbounded nonlinear branch merge and arbitrary nonlinear clock handoffs inside branch operands remain open |
| Property-local variables across ranged/composite consequents | In progress | Direct ranges and nested finite ranges use per-attempt payload. Nested ranges expand into fixed endpoint paths under `--assert-unroll-limit`, so a failed continuation from an earlier endpoint does not discard later candidates. Each path clones its attempt frame before executing match-item writes, including bounded repetition, finite-window `within` placements, and the minimum endpoint of `[*m:$]` when an implication consequent uses first-success semantics. Direct finite/unbounded ranged antecedents preserve prefix capture and endpoint-local writes independently for `|->` and `|=>`; direct exact/ranged/unbounded `[*]`, `[->]`, and `[=]` streams preserve endpoint-local writes through fixed-linear consequents. Finite and unbounded repetition of a fixed-linear multi-cycle operand preserve property locals across overlapping attempts; every unbounded antecedent endpoint snapshots its payload before the producer advances. Finite variable-endpoint operands under unbounded repetition retain one queued payload record per live path. General nonlinear composition remains open |
| Multiple simultaneous sequence endpoints | In progress | Cover-sequence `or`, fixed-linear sequence-`or` implication/followed-by antecedents, finite and nested ranged delays, finite variable-length `within`, recursively nested finite `and`/`intersect`, finite and unbounded repetition of fixed-linear or finite variable-endpoint multi-cycle operands, exact/ranged/unbounded goto repetition, and exact/ranged/unbounded nonconsecutive repetition preserve all tested endpoint multiplicity. Every successful `within` placement is an independent composite match, including payload-free placements that share one outer endpoint. Payload-bearing parallel branches additionally carry an independent automatic local frame to cover sequences and antecedent continuations. A finite multi-endpoint sequence used directly as a property resolves at most once per evaluation attempt: its first successful endpoint emits one pass, or complete exhaustion emits one failure; the equivalent cover sequence publishes every match. Finite/unbounded ranged and direct `[*m:n]`/`[*m:$]`/`[->m:n]`/`[->m:$]`/`[=m:n]`/`[=m:$]` antecedents preserve each endpoint for both implication and followed-by consumers. A finite or unbounded ranged antecedent, or a sequence-`or` whose leaves are fixed, finitely endpoint-expanded, or direct unbounded ranges, inside an independently disabled named property retains every child consequence and clones property/sequence locals per endpoint. Asynchronous disable and assertion kill cancel the producer plus all pending children. An open-ended producer remains pending at EOS instead of fabricating one aggregate action. Goto/nonconsecutive occurrence streams may additionally pass through a finite fixed-linear suffix before publishing followed-by endpoints. General unbounded nonlinear, multiclock, and nested-`within` endpoint composition remains open |
| Followed-by (`#-#`, `#=#`) | In progress | Boolean, fixed-length, fixed-linear sequence-`or`, finite/unbounded ranged, finite variable-length `within`, and direct exact/ranged/unbounded consecutive/goto/nonconsecutive repetition antecedents preserve non-vacuous antecedent failure and overlapped/nonoverlapped consequent timing. Every ranged/within/sequence-`or`/repetition endpoint starts an independent consequent and carries attempt-local payload. Runtime consecutive rejection and every unfinished occurrence/repetition attempt execute the correct user failure action; cancellation removes pending attempts from EOS accounting. Goto and nonconsecutive occurrence repetition may feed a finite fixed-linear suffix before `#-#`/`#=#`; finite consecutive repetition may likewise feed an additional fixed-linear suffix, with every expanded path retaining its own property-local payload. A fixed-linear outer implication may gate these forms, and a single-outcome linear followed-by property may be an operand of property `implies`/`iff`. General recursively nested nonlinear composition remains open |
| Complex `and`, `or`, `intersect`, `within`, `first_match` | In progress | Direct finite/unbounded `first_match`, implication-consequent `first_match`, implication-antecedent `first_match`, finite fixed-linear sequence-`or`, and finite parallel sequence-`and`/`intersect`/`within` execute ordered match items with per-attempt locals. `first_match` discards later endpoint times but retains every independently evaluated match tied at the earliest time; each retained endpoint carries its own payload into an overlapped or nonoverlapped fixed-linear consequent. Finite `and`, variable-length `within`, and common-window `intersect` share a process scheduler backed by independently evaluated operand threads and explicit endpoint tokens. Finite `and` and `intersect` may be recursively nested: `and` forms the Cartesian endpoint product and completes at the later endpoint, while `intersect` retains every equal-window pair. Finite `throughout` operands add the guard to every sampled tick of each expanded path, including endpoint checks inside parallel `intersect` plans. Multiple finite range sites per leaf retain duplicate same-tick paths. Successful branches execute ordered match items in branch-private local frames, including direct property/consequent first-success use and all-endpoint cover/antecedent use. Illegal cross-operand reads and blocked flow-out after both operands assign are diagnosed recursively per IEEE 1800-2023 16.10. Direct assertion/cover, implication consequents, implication/followed-by antecedents, cover-sequence all-endpoint publication, disjoint exhaustion, disable cancellation, and same-tick overlapping multiplicity have exact tests. An arbitrarily nested property conjunction of direct implications with single-cycle antecedents and fixed-linear consequents uses one per-attempt merged schedule. Fixed-linear property disjunctions work both as direct implication consequents and as bare top-level properties. Finite ranged paths publish candidate endpoints into the same schedule: the first success completes once and failure occurs only after all branches exhaust. Unbounded match-item parallel operands, unbounded outer `within`, nested `within`, multiclock operands, and general mixed unbounded composition remain clean Unsupported boundaries |
| Complete repetition forms, including zero and ranged nonconsecutive cases | In progress | Exact empty-match concatenation, `[->m:$]`, `[=m:n]`, `[=m:$]`, exact/ranged/unbounded zero-count goto/nonconsecutive concatenations, bounded consecutive repetition of finite variable-endpoint payload paths, and finite/unbounded repetition of fixed-linear or finite variable-endpoint multi-cycle sequences have executable endpoint tests. A direct finite `[*m:n]` sequence property expands into branch-private endpoint paths but delivers one existential result; an independent sampled-history oracle checks 31 passes and 65 exhausted attempts even though nine starts have two matching endpoints. The unbounded multi-cycle tests distinguish direct/consequent first-success from all-endpoint antecedent/cover streams, preserve same-tick duplicates and queued payload snapshots, stop on operand rejection, and cancel suspended producers with `disable iff`. Bare cover sequences publish every endpoint for exact/ranged/unbounded goto and nonconsecutive repetition; direct finite/unbounded consecutive, goto, and nonconsecutive ranges publish independent `|->`/`|=>` outcomes and preserve match-item payload through fixed-linear consequents. General nonlinear repetition operands remain open |
| Temporal `if`/`case` in pass, cover, and negated contexts | In progress | Linear and supported finite nonlinear selected branches use independent process-backed continuations with exact pass/fail/vacuous/cover outcomes. Explicit items, default, no-match vacuity, unequal completion times, same-tick attempt multiplicity, negation of pass/fail/vacuous outcomes, nested/delayed implication continuations, destination-clock selection, and use of a selected property-control result as the prefix of a later fixed-delay sequence suffix are executable. Unbounded and arbitrarily nested multiclock branch composition remains open |
| `strong` / `weak` around general property expressions | In progress | `s_always`, `s_nexttime`, `eventually`, and process-backed `strong(sequence)` EOS actions are covered. EOS accounting groups every registered fork child under its root assertion attempt, so nested process branches do not duplicate actions; overlapping root attempts remain distinct and `$assertkill` removes killed attempts. A bounded `always[m:n]` or `s_always[m:n]` may contain a fixed-linear sequence, a direct finite materializable sequence including exact repetition and ranged paths, a finite sequence-`or` whose branches may contain those forms, a single-cycle implication with a finite sequence-`or` consequence, another single-outcome implication, or a direct supported `until`/`eventually`/`nexttime` property operand. Every window tick starts an independent inner attempt and each materialized sequence path clones property-local payload before ordered match items, with exact aggregate pass/fail/vacuity, asynchronous cancellation, and weak/strong EOS outcomes. Other nonlinear and multi-endpoint compositions remain open |
| `expect` statement | In progress | A single linear, finite-ranged, finite-repetition, sequence-`or`/`and`, finite-window `within`, or common-window `intersect` attempt starts on the next property clock, blocks its caller, resumes after Observed, executes exactly one pass/fail action after endpoint success/exhaustion, and captures automatic task arguments independently. Linear cross-clock concatenation and nonoverlapped implication return from the destination Observed region. A destination-clock property `if`/`case` may select the supported finite nonlinear branches and returns only after their exact destination-clock endpoint. Unbounded nonlinear expressions and arbitrary nested clock handoffs remain open |
| Checker-contained assertions | Done | Checker instances use the same NFA/PExpr paths as modules. Two independent checker instances pass executable tests with default clocking/default disable, property and named-sequence locals, ranged endpoints, overlapping payload attempts, and exact assert/cover actions. Remaining checker-declaration restrictions are outside SVA lowering |

Latest Stage 2 increment (2026-09-05): a single-cycle implication antecedent may carry
property-local or external match-item payload into a finite Boolean
`always[m:n]`/`s_always[m:n]` consequence. Each root attempt owns its capture and
window state, so adjacent overlapping starts, `|->`/`|=>`, ordinary rejection,
declaration initialization, asynchronous `disable iff`, and strong/weak EOS action
multiplicity are executable. Direct `nexttime[n]`/`s_nexttime[n]` consequences now use the
same root-attempt ownership, with a constant-size automatic counter rather than an AST expanded
once per tick. Adjacent captures, zero and positive counts, `|->`/`|=>`, exact failure, cover,
asynchronous cancellation, declaration initialization, and two simultaneous strong/weak EOS
outcomes are executable. A direct supported `until`, `eventually`, or `nexttime` property may now
also be the bounded-window operand; every offset owns an independent coroutine and the outer root
publishes one aggregate ordinary or EOS outcome. General nonlinear/multi-endpoint window operands,
and `nexttime` nested below a more general property-outcome composition, still require the general
nested outcome/payload producer and remain explicit Unsupported boundaries.

## Stage 3: clocks, four-state behavior, and external APIs

Stage 3 priority is sampled/four-state correctness and real-project acceptance
first. General nonlinear multi-clock composition and the remaining sequence
method combinations are intentionally last because they are uncommon and have
high implementation cost. The already supported common linear cross-clock and
`.triggered`/`.matched` paths remain regression gates.

| Item | Status | Implementation / acceptance criteria |
|---|---|---|
| Nested and multi-clock sequences/properties | In progress | Linear `##0`/`##1` concatenation and overlapped/nonoverlapped implication use per-attempt clock handoffs, including the simultaneous-clock boundary, destination clock flow, local payload, `expect` blocking/resumption, and `disable iff` cancellation. A destination-clock property `if`/`case` may select finite sequence `or`/`and`/`intersect`/`within`/repetition branches; every endpoint delay and implicit sampled-value function remains in that destination domain. Arbitrary clock handoffs inside nonlinear operands and multiple semantic leading clocks remain open. |
| Sampled-value functions with explicit/nested clocks | In progress | Gated `$past` and `$past` with an explicit fourth-argument clock have independent executable history tests. With `--fourstate`, direct `$isunknown($past(...))` carries parallel validity and unknown/Z-mask histories: both the IEEE 16.5.1 default before enough samples exist and dynamically assigned X or Z values after valid samples are executable for directly assigned packed module variables and fixed unpacked-array elements. `$rose`, `$fell`, `$stable`, and `$changed` accept a standard explicit `clocking_event`, compare the current context sample against the strictly prior explicit-clock sample, and have exact executable X/Z-transition counts for that storage subset. A process-backed assertion may use `$sampled(...)` in `disable iff`: the sampled proxy changes only on the assertion clock, cancels every live attempt when its sampled value becomes true, and ignores a pulse wholly between assertion clocks. Nonlinear nested clock flow and broader storage/expression shapes remain open |
| Four-state SVA semantics | In progress | Under `--fourstate`, hidden unknown/Z masks are allocated before tristate lowering and accompany directly assigned packed integral variables, packed arrays, fixed unpacked arrays of packed integral elements, one-dimensional dynamic arrays, queues, and associative arrays of packed integral elements, packed structs, and packed unions through constants, variable references, constant and dynamic selects, concatenation/replication, casts/extensions, conditional merges, bitwise, logical, and reduction operations, shifts, integral arithmetic, relational/logical/case/wildcard equality, `inside` matching, sampled histories, `$isunknown`, `$onehot`, `$onehot0`, `$countones`, `$countbits`, and assertion Boolean conversion. Mask expressions are normalized as unsigned two-state vectors across the 64-bit/wide boundary, including mixed-width comparisons; `$countbits` lowers its control expressions before an enclosing comparison copies the known result, preserving literal Z controls. The bit-vector system functions count known zero/one/X/Z states exactly, accept dynamic X/Z control expressions, and return a known result even when their source contains X/Z. `$onehot`, `$onehot0`, and `$countones` also accept a side-effecting value expression when its independently derived unknown mask is pure; the value side effect executes exactly once. An X/Z dynamic read index produces an X result instead of reading an arbitrary two-state index. Whole-variable assignments and packed bit/part/member writes update the same shadow storage; a known dynamic index updates value and masks together, while an X/Z write index suppresses all three writes because no element is selected. Dynamic-array `new`, `new` with copy, resize, and `delete` keep parallel mask arrays and the IEEE default-X value synchronized. Queue indexed and `$`-relative reads/writes, push, insert, indexed delete, pop (including discarded results), and whole delete keep value and parallel mask queues synchronized. One-dimensional associative arrays preserve default X, explicit assignment-pattern defaults, known-key X/Z values, unknown-key read fallback and write suppression, deletion, copy, automatic-task capture, class-member access, and concurrent assertion sampling. Ordinary packed and fixed-unpacked module input/output connections receive parallel hidden mask ports, so X/Z survives from a parent expression into a child assertion and back through a variable output without changing the public top-level C++ API. Hierarchical Verilation now transports packed logic through the standard DPI `svLogicVecVal` aval/bval ABI instead of exposing compiler shadow ports in its generated SystemVerilog wrapper; both the protected child assertion and the parent assertion preserve exact X versus Z. Packed net outputs and inout/tri connections carry the same masks through pins. Same-strength drivers retain an active X beside Z, ignore inactive Z contributions, and resolve a known-zero/known-one conflict to X; interface and modport contributions use the same resolution. Internal automatic task/function packed or fixed-unpacked input, output, inout, ref, and const-ref formals use a hidden mask ABI, and automatic packed or fixed-unpacked task locals carry the same masks through assignments, procedural returns, and detached assertion frames after the caller returns. Standard DPI-C imports and exports use the external `svLogic`/`svLogicVecVal` ABI while bridging scalar logic, narrow/wide packed vectors, packed structs/unions, and one- or multidimensional fixed unpacked arrays through independent X/Z masks for input, output, and inout arguments; the IEEE-legal single-bit `logic` function return also preserves X versus Z in both directions. Internal functions may also return a packed four-state value: one call atomically produces the ordinary value and hidden X/Z masks, including nested calls, no-argument calls, dynamic X/Z inputs, multiple calls in one expression, and calls from detached automatic assertion frames. Impure returns stay at their original expression position, so selected conditional arms execute exactly once and short-circuited operands do not execute; control-flow temporaries and dynamic assertion frames carry the same mask tuple. Ordinary procedural `case`, `casez`, `casex`, and `case inside` use exact value/X/Z-mask predicates, preserving source item order, wildcard direction, ranges, default selection, and uniqueness/priority checks. `case inside` applies asymmetric wildcard equality: only X/Z item bits are don't-cares, while an unknown selector in a cared bit or an unknown range comparison does not match. Side-effecting procedural selectors and items remain at their original source position, preserve lazy source ordering, and execute exactly once while their ordinary value and X/Z masks are captured atomically. Sensitivity lists and procedural event controls compare an internal exact value/X/Z signature: plain change detects X-to-Z even when the ordinary payload is unchanged, while `posedge`, `negedge`, and `edge` follow the IEEE transition table. Packed four-state function returns and supported bit-vector system functions may be used in these expressions; lifted side-effecting indices and controls execute once per scheduler evaluation rather than once per mask representation. Four-state `case matches` remains a clean Unsupported boundary. Logical results retain four-state type information through width checking, so constant folding cannot erase dynamic X/Z truth before mask lowering. Logical equality returns a known mismatch even when other bits are X/Z, and fixed unpacked aggregate `==`, `!=`, `===`, and `!==` recurse through every one- or multidimensional element without applying C++ bitwise operators to aggregate storage. Public packed variables, packed bit selects, wide values, and fixed-unpacked elements expose their ordinary value plus hidden X/Z masks through VPI scalar, vector, binary, octal, hexadecimal, decimal, and integer formats; VPI X/Z writes update the masks, known writes clear them, and value-change callbacks observe pure X-to-Z changes even when the ordinary payload is unchanged. VPI force/release also updates the forced read value and its X/Z masks atomically for packed variables, continuously driven nets, wide values, and fixed-unpacked elements; release restores continuous drivers immediately and preserves procedural forced state until the next assignment, matching the storage kind. Exact executable tests cover dynamic X and Z truth, controlling values for `&&`/`||`, controlling and unknown results for unary `&`/`|`/`^`, replication, known and unknown dynamic read/write indices, partial writes, packed struct/union member aliases, packed-array elements, multi-bit conditional truth, known and unknown arithmetic/relational/shift results, RHS wildcard masks, LHS unknowns with and without a controlling known mismatch, implication vacuity/consequents, cover, `disable iff`, valid `$past`, `$stable`/`$changed`/`$rose`/`$fell`, the four common bit-vector system functions, 64/65/128/129-bit same- and mixed-width equality, hierarchical packed and fixed-unpacked input/output transport, packed net-output and inout transport, same-strength tri and interface/modport resolution, one- and multidimensional fixed-unpacked element reads and writes, whole fixed-unpacked logical/case equality, dynamic-array allocation/copy/shrink/delete and element reads/writes, queue mutation and element access, associative-array defaults/copy/delete/key access/class members, fixed-unpacked automatic task/function formals and locals, positional and named task calls, function calls and returns, local copies, every supported task-port direction, exact X/Z case equality after procedural return, standard DPI-C import/export round trips, procedural `case`/`casez`/`casex`/`case inside`, exact X/Z change/edge event counts in both `always` and procedural waits, VPI X/Z read/write/callback behavior, VPI force/release behavior, and hierarchical Verilation packed-logic round trips with child and parent SVA checks. True nets still use tristate driver resolution, while variable Z is stored as value-plus-mask state. Nested dynamically sized or unpacked container elements, complex tristate expressions, other unsupported operators, top-level non-VPI X/Z injection, and DPI open-array/dynamically sized compound shapes remain open. |
| Sequence endpoint methods (`triggered`, `matched`) and event controls | In progress | `.triggered` is visible from the source endpoint through the remainder of its time slot; `.matched` carries an endpoint to the first subsequent destination-clock observation, including the simultaneous source/destination boundary. Named-sequence event controls support fixed/ranged delay, sequence `or`, and exact/ranged goto repetition. Automatic typed actuals have independent per-invocation monitors for direct/compound waits; one wait can combine multiple dynamic `.triggered`/`.matched` instances with a joint event sensitivity. Full nonlinear/multiclock sequence composition and function-context activation remain open. (`ended` is a legacy method, not part of the IEEE 1800-2023 endpoint-method set.) |
| Assertion control system tasks | In progress | Context-wide and per-instance type/directive controls, pass/fail/vacuous controls, NFA and PExpr kill, exact assertion lists, hierarchical scope selection, runtime directive masks, and runtime levels 0/1/2 use one state model. Every detached PExpr fork child registers the owning assertion state, so `$assertkill` still terminates delayed endpoint consequences after their producer exits. Relative and absolute paths, generated arrays, child-origin controls, empty current-scope no-ops, selective UNIQUE/UNIQUE0/PRIORITY type masks, and handle-selective Assertion VPI control have executable tests. Runtime directive selection is checked in context-wide, exact-list, hierarchical inline, and hierarchical no-inline builds. |
| Assertion VPI visibility and callbacks | In progress | Static assertion handles now expose concurrent assert/assume/cover/restrict and immediate assert/assume/cover objects, including source location, retained user hierarchy under module inlining, global/instance iteration, `vpiScope`, and `vpi_handle_by_name`. Handle-selective control reuses the `$assertcontrol` state. `vpiAssertCoverage` exposes 64-bit attempt/success/failure/vacuous/disable/kill counters, and `vpiCoverageReset` resets one assertion's counters and live process-backed attempts without disturbing peer instances. Sparse assertion metadata is emitted by the generated symbol-table constructor, so startup routines discover and control handles before the first model evaluation; inline, no-inline, and split-constructor builds are executable. `vpi_register_assertion_cb` supports all eleven per-assertion control reasons. It also carries exact start/success/failure/vacuous/disabled-evaluation events, including `attemptStartTime`, for immediate assertions, direct concurrent assertions, process-backed PExpr attempts, and recursive liveness-binary roots whose automatic token survives ordinary completion or strong EOS. Clock-step mode can be enabled or disabled for an anticipated process-backed attempt before it starts; exact step-success/failure callbacks report distinct state transitions, and reset, kill, and `disable iff` remove the selected attempt's pending steps. Static set-valued NFA assertions explicitly reject lifecycle and step callback registration because their merged state does not yet preserve root-attempt identity or same-state multiplicity. Matched-expression handles/payload, internal liveness-tree step callbacks, and exact static-NFA lifecycle callbacks remain open. |
| VCS differential suite | Open | Same source, seed, clocking, and expected action counts on both simulators |

### Four-state residual issues tracked by SVA development

The passing focused four-state regressions prove only the documented whitelist.
They do not yet make `--fourstate` a complete SystemVerilog four-state model. The
following issues remain explicit acceptance blockers or deferred boundaries:

- **Representative-design performance:** the known-value four-state Fastfwd
  model is about 7.8 times slower than its two-state model, above the frozen
  five-times single-workload gate. The smaller P11 workload measures 1.44 times
  simulation time, 1.90 times generated model source, an 80-byte final executable
  increase, and no measurable runtime RSS increase. Correctness is accepted for
  this checkpoint; representative performance is not.
- **Benchmark coverage:** the P11 B0/B1/B2/B3 checkpoint is only one workload.
  The wider benchmark matrix and a fresh latest-compiler Fastfwd measurement are
  still required before accepting the performance architecture.
- **Container coverage:** one-dimensional dynamic arrays, queues, associative
  arrays, and packed aggregate elements are covered. Nested dynamically sized
  containers and other nested unpacked container shapes remain outside the
  verified contract.
- **Net and primitive semantics:** same-strength resolution is covered. Unequal
  drive strength, complex tristate expressions, `tran`/`rtran`, MOS primitives,
  `trireg`, and UDP behavior remain unsupported or unverified.
- **External X/Z transport:** VPI and supported DPI-C/hierarchical interfaces
  preserve X versus Z. Top-level non-VPI X/Z injection, DPI open arrays, and
  dynamically sized compound DPI shapes remain open.
- **Tool integrations:** SystemC, save/restore, SAIF, SDF/`specify`, and automatic
  toggle/expression/FSM four-state coverage combinations are not in the accepted
  whitelist. Automatic line coverage is supported.
- **Language breadth:** operators and storage shapes not named in the Stage 3
  whitelist, including four-state `case matches`, require either executable
  semantics or an early clean Unsupported diagnostic; they must never silently
  collapse to two-state behavior.
- **Commercial differential evidence:** a same-source, same-seed VCS differential
  suite with exact assert/cover action counts and EOS outcomes is still open.
- **Project revalidation:** Fastfwd and AXI4 AVIP passed earlier project gates, but
  all downloaded projects have not yet been rerun after the latest four-state
  changes. A passing repository regression is necessary but does not replace
  those external-project gates.

The latest complete repository regression after these changes passed 6948 tests,
failed 0, and skipped 148 in 65 minutes 53 seconds. This closes the outstanding
two-state compatibility regression checkpoint, but not the four-state acceptance
items above.

### Remaining common-use SVA priorities

This list is intentionally narrower than every legal IEEE composition. It ranks
the remaining gaps by expected use in RTL and verification environments; general
nonlinear multi-clock composition and uncommon sequence-method contexts remain last.

1. **Nested named-property reuse with local control:** a named property with an
   inner `disable iff` is supported as the direct consequence of a fixed-linear
   `|->`/`|=>`, including ordinary and `local input` formal capture, property-local
   storage and declaration initialization, payload-free wrapper-property calls,
   asynchronous cancellation, ordinary pass/fail/cover outcomes, overlap, and
   explicit strong/weak EOS behavior. A fixed-linear wrapper may also call an
   unclocked chain of properties or named sequences with their own locals,
   local-input captures, declaration initializers, and match items; every call
   site receives fresh activation storage. A wrapper body may be a fixed,
   single-endpoint implication tree and preserves child-property payload and
   vacuity. Local clocks, nonlinear named sequences, multi-endpoint nested
   implications, and placement inside general property operators remain open.
1. **Temporal operands of bounded `always`/`s_always`:** fixed-linear, direct
   finite materializable sequence, finite sequence-`or`/`and`/`intersect`/`within`, and
   single-outcome implication forms are supported, as are direct supported `until`, `eventually`,
   and `nexttime`
   operands with independent per-offset attempts and aggregate ordinary/EOS
   outcomes. Exact repetition, finite ranged paths, sequence-`or` branches, both parallel
   operands, and every legal `within` placement clone attempt-local payload before ordered match
   items. General nonlinear property trees and other multi-endpoint compositions remain open.
1. **Nonlinear `first_match` with match items:** finite linear and several ranged
   forms work. Match-item payload on an unbounded or arbitrarily nested operand is
   still unsupported. This matters for dynamic-delay/repeat SVA idioms that capture
   a counter in a local variable.
1. **Local payload through unbounded composition:** common finite `within`,
   `and`, `intersect`, repetition, implication, and followed-by paths are covered.
   Unbounded nested `within`/branch/repetition combinations can still reject a legal
   property rather than carrying one payload record per endpoint.
1. **General sequence operands of `eventually`/`s_eventually`:** fixed delay,
   finite range, sequence `or`, finite repetition, and their common implication
   forms execute. Arbitrary unbounded nonlinear operands remain open. Direct
   delayed-sequence eventually cancellation is now a focused regression: a killed
   attempt must not publish a phantom strong failure, weak success, or cover hit at
   end of simulation.
1. **Nonlinear `expect`:** linear, finite-ranged, repetition, sequence `or`/`and`,
   finite `within`/`intersect`, and common clock handoffs block and resume correctly.
   Unbounded nonlinear expressions remain unsupported. `expect` is useful in
   procedural testbenches but less common than concurrent assertions.
1. **Exact lifecycle for static-NFA assertions through Assertion VPI:** object
   discovery, metrics, control, and process-backed exact attempts work. Static-NFA
   lifecycle/step callbacks still reject exact-attempt registration because the
   compact state representation merges attempt identity.

Regression hygiene is part of this work: several historical `_unsup` filenames or
unused `.out` files describe diagnostics that the current compiler no longer emits.
They must be converted to executable behavior tests or retained only when their
driver still proves the intended diagnostic; filenames and old golden text are not
accepted as evidence of a current feature gap.

### 2026-09-07 scoped pause checkpoint

The usage-driven implementation stage is complete at the agreed stopping boundary:

- Common single-clock combinations include process-owned attempt identity, payload,
  endpoint multiplicity, `throughout` with goto repetition, and an unbounded
  `first_match` antecedent followed by a finite ranged consequence. The IEEE A/B
  matrix passed 43/43 after these changes.
- The common four-state SVA contract was revalidated with all seven reproducible
  suites: smoke 4/4, numeric 6/6, lowering 10/10, scheduling 4/4, nets 5/5,
  observation 8/8, and negative diagnostics 11/11. Eight additional assertion,
  sampled-history, hierarchy, stream, unpacked, and wildcard drivers also passed.
- The high-value Assertion VPI subset is accepted: assertion discovery and lookup,
  hierarchy and scope, selective enable/disable/kill, coverage counters and reset,
  and ordinary lifecycle callbacks. Inline/no-inline, hierarchical control, and
  process-backed kill gates passed 7/7.
- Fastfwd was rebuilt from its original sources in 41.67 seconds. `tc001` and
  `tc0f1` passed with zero UVM errors or fatals in 1.25 and 0.33 seconds. AXI4 AVIP
  passed 65 writes and 65 reads (130/130) in 221.24 seconds, below the 270-second
  project gate.

Work intentionally deferred at this checkpoint is the low-frequency architectural
tail: arbitrary unbounded nonlinear composition, general nonlinear multi-clock
handoffs, uncommon sequence-method contexts, exact lifecycle/step callbacks for the
set-valued static NFA backend, matched-expression VPI payloads, and language-wide
four-state facilities such as unequal drive strength, tran/MOS/trireg/UDP,
SystemC/save/restore/SDF, top-level non-VPI X/Z injection, and dynamically sized DPI
open-array compounds. These remain explicit supportedness boundaries rather than
silent approximations.

## Regression and performance gates

During development, run the directly affected SVA tests first. Before declaring
a stage complete:

1. Run all SVA/property/sequence/assertion regressions.
1. Run formatting and static checks required by `AGENTS.md`.
1. Run the full `make test` regression.
1. Run AXI4 AVIP `axi4_back_to_back_write_read_test` with 130 transactions; the
   Verilator simulation time must remain below 270 seconds on the established
   benchmark setup.
1. Differentially run new semantics on VCS where available and record action
   counts and end-of-simulation behavior, not only process exit status.
1. Compile and simulate the real `assert`/`cover` assets in the downloaded
   fastfwd, AXI/UVM, Pulpino SPI, I3C, AXI Matrix, and OpenTitan candidates that
   actually contain SVA.
1. Implement and pass the clause-mapped self-checking suite derived from the
   official IEEE/Accellera material. The matrix must contain at least 100
   distinct semantic test points; parser-only acceptance does not count as a
   passing semantic test.

## Current work log

- 2026-09-06: Added finite sequence-`within` and `intersect` operands to
  process-owned bounded `always`/`s_always`, both directly and below a
  single-cycle implication. Every bounded-window child owns an independent
  endpoint schedule: `within` retains each legal inner placement, while
  `intersect` pairs only equal completion endpoints. Exact tests cover overlapping
  windows, branch-local payload, implication vacuity, exhaustion, asynchronous
  cancellation, declaration initialization, one strong EOS action per root
  attempt, and dedicated endpoint-expansion limit diagnostics.

- 2026-09-06: Added finite sequence-`and` operands to process-owned bounded
  `always`/`s_always`, both directly and below a single-cycle implication. Each
  bounded-window child starts an independent parallel endpoint schedule; the two
  operands retain distinct automatic payload, complete at the later paired endpoint,
  and publish one aggregate pass or failure. Exact tests cover overlapping window
  children, property declaration initialization, implication vacuity, asynchronous
  cancellation, one strong EOS failure per root attempt, and a dedicated Cartesian
  endpoint expansion-limit diagnostic.

- 2026-09-06: Extended the independently disabled named-property sequence-`or`
  producer with direct unbounded ranged leaves. Every endpoint from the open
  branch starts its own consequence alongside fixed or finitely expanded
  siblings, including tied endpoints, while retaining a branch-private copy of
  property-local and match-item payload. Exact tests cover mixed pass/fail
  outcomes, direct and implication-wrapped property calls, cancellation before
  and after an endpoint, assertion kill, and an open producer at EOS. The open
  producer publishes no fabricated aggregate outcome when it has not completed.

- 2026-09-06: Enabled a finite sequence-`or` antecedent whose fixed-linear or
  finitely endpoint-expanded branches live inside an independently disabled
  named property. The existing branch endpoint producer now owns each
  consequence under the nested activation race, so differently timed endpoints
  retain independent local payload and may publish a pass and failure from the
  same property attempt. Exact tests cover inline and named fixed-linear
  sequences, inline and named lower/upper ranged endpoints alongside a later
  fixed endpoint, bounded consecutive repetition, mixed pass/fail outcomes,
  complete antecedent exhaustion, asynchronous disable after one endpoint,
  initially disabled initialization, direct and implication-wrapped property
  calls, and assertion kill. Other open nonlinear endpoint producers remain a
  clean Unsupported boundary.

- 2026-09-06: Extended independently disabled named properties to direct
  unbounded ranged antecedents. The existing endpoint producer now remains
  owned by the nested activation race, clones property locals for every match,
  and publishes each detached consequence independently. The same ownership
  works when a finite outer ranged antecedent starts an inner unbounded
  producer. An asynchronous `disable iff` or `$assertkill` terminates the open
  producer and all pending child consequences; EOS leaves an unmatched producer
  pending without inventing an aggregate pass/fail action. Exact tests cover
  two passing endpoints, a mixed pass/fail pair, direct property-instance use,
  finite-to-unbounded nesting, initial disable, active cancellation, assertion
  kill, and EOS with no endpoint. Sequence-`or` and other nonlinear unbounded
  antecedents remain clean Unsupported boundaries.

- 2026-09-06: Added finite ranged-antecedent implications inside independently
  disabled named properties. Each matching endpoint now owns a clone of every
  property, nested-property, and named-sequence local before starting its child
  consequence. A per-activation outstanding counter keeps the disable race
  alive until all detached child consequences resolve, while an asynchronous
  disable still cancels the search and every pending child. The executable
  regression distinguishes two simultaneous passes from a shared-local bug,
  checks a mixed pass/fail pair, complete antecedent exhaustion, active
  cancellation after a child has started, and initially-disabled initializer
  suppression. The later unbounded implementation reuses the same endpoint
  frames while retaining an open producer until cancellation or EOS.

- 2026-09-06: Extended independently disabled named-property activation from a
  fixed single outcome to a finite ranged sequence outcome. The range searches
  its candidates inside the nested activation frame, succeeds at the first
  matching endpoint, rejects only after complete exhaustion, and propagates
  asynchronous cancellation without converting it into a Boolean result. The
  same path accepts a finite ranged named sequence inside the property. Exact
  tests cover adjacent overlapping payloads, lower and upper endpoints,
  complete exhaustion, initially-disabled initializer suppression, active
  cancellation, direct and implication use, property `or`/`not`, and cover
  actions. Unbounded ranges remain separate work because their EOS rules are
  different.

- 2026-09-06: Extended an independently disabled nested property's body from a
  fixed sequence to a fixed single-endpoint implication tree. The implication
  lowering now starts recursively instantiated child properties at the actual
  antecedent endpoint and retains wrapper initializers, match-item payload, and
  child locals in one activation frame. Two adjacent successful attempts, one
  ordinary rejection, asynchronous cancellation, and initially-disabled
  initializer suppression have exact action counts. The later finite
  ranged-antecedent implementation extends this activation model without
  collapsing endpoint multiplicity.

- 2026-09-06: Added fixed-linear named-sequence calls below an independently
  disabled nested property. Sequence local variables now join the explicit
  property activation frame instead of the ambient substitution vector, while
  local-input capture and declaration initialization execute in a `##0`
  call-site prologue. A legal sequence initializer no longer inherits the
  function/task implicit-static warning path because SVA lowering gives it
  per-evaluation storage. The executable test proves two overlapping payloads,
  wrapper/sequence initializer counts, match-item flow, asynchronous
  cancellation, and initially-disabled suppression. At that checkpoint, a
  ranged named sequence remained a generated Unsupported case and no longer
  left a stale reference
  that triggers a post-diagnostic internal error.

- 2026-09-06: Generalized nested named-property activation through a fixed-linear
  wrapper with its own property-local state. Property calls are now instantiated
  recursively after their actuals are specialized: each call site contributes
  fresh automatic locals to the owning attempt frame, while local-input capture
  and declaration initializers remain as a `##0` prologue at the nested call's
  actual start point. The regression first failed on the prior residual property
  reference, then proved two adjacent overlapping payloads through a three-level
  chain, independent wrapper/middle/leaf initializers, a leaf match item,
  asynchronous cancellation, and suppression of every initializer when the
  wrapper starts disabled. Local clocks and multi-endpoint nested implications
  remain explicit boundaries.

- 2026-09-06: Extended an implication consequence that calls a named property
  with its own `disable iff`. Each nested activation now allocates an automatic
  frame for property-local variables and `local input` formals, runs declaration
  initializers only when the activation is not disabled, and races the active
  body against asynchronous cancellation. Payload-free wrapper properties are
  specialized after call-site formal substitution, so captured values can flow
  through multiple named-property layers without mutating declaration ASTs.
  Explicit strong and weak nested sequences now publish their exact pending EOS
  outcome. The executable regression uses adjacent overlapping starts to prove
  independent payloads, checks initializer suppression, ordinary failure and
  cover actions, wrapper forwarding, cancellation, and strong/weak EOS counts.

- 2026-09-06: Added finite sequence-`or` operands to process-owned bounded
  `always[m:n]`/`s_always[m:n]`, both directly, as a per-window implication consequence,
  and with the bounded always itself below a single-cycle implication.
  Each window offset and each disjunction branch receives an automatic payload frame;
  bounded repetition and finite ranged branches are expanded into independent realizations
  before the first-success/exhaustion scheduler runs. Executable tests distinguish left/right
  branches across adjacent offsets, branch-local match-item values, ordinary rejection, sibling
  cancellation, and one strong EOS action despite several pending child processes. Endpoint
  expansion over `--assert-unroll-limit` has a dedicated clean diagnostic.

- 2026-09-06: Extended process-owned bounded `always[m:n]`/`s_always[m:n]`
  operands to direct finite sequence materialization. Exact consecutive repetition
  and finite ranged paths now run in an independent automatic payload frame for
  every window offset. Same-tick completion and capture, ordinary rejection,
  sibling cancellation, declaration initialization, and ordered match-item state
  have exact executable checks. Unbounded, goto/nonconsecutive, multiclock, and
  general nonlinear operands remain explicit boundaries.

- 2026-09-06: Added process-owned bounded `always[m:n]`/`s_always[m:n]` operands
  for direct supported `until`, `eventually`, and `nexttime` properties. Every
  window offset launches an independent coroutine under one root attempt; the
  first rejecting operand rejects the root, all successful operands publish one
  aggregate pass/cover outcome, and an unfinished weak or strong outer window
  publishes exactly one corresponding EOS result. The executable regression
  distinguishes direct and implication-consequent paths, same-tick and staggered
  operand completion, ordinary rejection, asynchronous `disable iff` cancellation,
  and exact weak/strong EOS actions. The width and NFA ownership classifiers now
  preserve these temporal nodes for AssertPre rather than embedding an `AstPExpr`
  below `AstPropAlways`. General nonlinear/multi-endpoint window operands remain
  the explicit Unsupported boundary.

- 2026-09-05: Added a process-owned lowering for match-item/property-local payload
  flowing from a single-cycle implication antecedent into a direct
  `nexttime[n]`/`s_nexttime[n]` consequence. A 64-bit automatic wait counter keeps
  generated code constant-size and gives every overlapping root independent progress.
  The executable regression checks adjacent payload captures, `nexttime[0]`, `|->` and
  `|=>`, enclosing-storage capture, exact rejection, cover action, asynchronous
  `disable iff`, property initialization, and two pending strong/weak EOS outcomes.
  All ten directly adjacent nexttime/local/abort/kill regressions, the Werror compiler
  build, and warning-message coverage pass. Nested property-outcome composition remains
  a clean, covered Unsupported boundary rather than silently sharing payload. A fresh
  scan and execution of all 28 regression drivers whose source or driver names four-state
  behavior also passes, including hierarchy diagnostics, containers, DPI, functions,
  ports/nets, VPI/force, wide values, sampled history, and exact X/Z system functions.

- 2026-09-05: Added a process-owned lowering for match-item/property-local payload
  flowing from a single-cycle implication antecedent into a finite Boolean
  `always`/`s_always` consequence. The first prototype exposed shared nested-fork
  dynamic scope: two adjacent starts collapsed to one completion and `|=>` read the
  wrong capture. The final lowering uses one automatic sequential window state per
  root attempt, preserving two independent overlapping outcomes, correct nonoverlap
  alignment, first-failure resolution, declaration initialization, asynchronous
  cancellation, and strong/weak EOS actions. The new executable regression, all nine
  `always`/`s_always` drivers, all eight adjacent property-local/throughout drivers,
  `$assertkill`, abort, the Werror compiler build, and warning-message coverage pass.
  A fresh 28-driver four-state focused gate also passes; the option remains
  experimental until its wider Stage 3 acceptance gates are complete.

- 2026-09-05: Extended the exact four-state storage path to packed struct,
  packed union, and packed-array elements inside dynamic arrays, queues, and
  associative arrays. The mask container keeps one packed mask value per
  aggregate element, so whole-element assignments, member/packed-select writes,
  queue pushes, associative stores, and SVA cover reads preserve X versus Z
  without changing the container runtime ABI. The pre-fix regression produced
  twelve tristate Unsupported diagnostics; the generic type-capability change
  now passes alongside the existing dynamic-array, queue, associative-array,
  packed-expression, fixed-unpacked, wide-value, and DPI regressions. The DPI
  round trip now also proves the IEEE-legal single-bit `logic` import/export
  function return, packed struct/union arguments, and multidimensional fixed
  unpacked arguments in both C-to-SV and SV-to-C directions.

- 2026-09-05: Added an exact four-state DPI-C bridge for imports and exports.
  External signatures remain standard `svLogic`/`svLogicVecVal`; hidden internal
  unknown/Z arguments never leak into the C ABI. Scalar logic, narrow and wide
  packed vectors, and fixed unpacked arrays retain X versus Z through input,
  output, and inout arguments, including a C-to-SV exported callback. The same
  round-trip test exposed whole fixed-unpacked equality generating invalid C++.
  Case and logical equality now recurse through one- and multidimensional arrays,
  and packed logical equality correctly lets a known mismatch dominate unrelated
  X/Z bits. The compiler Werror build, the DPI round trip, and the focused wide,
  dynamic, and unpacked four-state regressions pass.

- 2026-09-05: Extended the experimental four-state mask path through packed net
  outputs, inout pins, ordinary tri nets, and interface/modport contributions.
  Same-strength resolution now retains active X contributions, ignores Z-only
  drivers, and produces X for known-zero/known-one conflicts. A self-checking
  port regression covers parent-to-child and child-to-parent transport, child
  readback, known-plus-Z, X-plus-Z, conflicting known drivers, fully undriven Z,
  and equivalent interface resolution. All 85 tristate/four-state drivers and
  all 21 sampled-value drivers pass. Fresh project gates also pass without
  source compatibility edits: Fastfwd builds in 36.12 s and runs `tc001`/
  `tc0f1` in 0.74/0.46 s, AXI Matrix produces `{{19,22},{43,50}}`, and both
  OpenTitan TL-UL extractions pass. AXI4 AVIP builds in 21.27 s and completes
  the 65-write/65-read back-to-back test with 130/130 transactions passing in
  220.12 s (91.88 CPU seconds), below the 270 s gate.

- 2026-09-05: Removed the remaining module-expression restriction on packed
  four-state function returns. A function call used in a continuous
  assignment or module input connection now yields one atomic value/X-mask/
  Z-mask snapshot at its exact expression position. The same expression-local
  lowering handles side-effecting `$onehot`, `$onehot0`, `$countones`, and
  `$countbits` arguments in instance pins without executing an index, source,
  or control expression twice. The new executable regression checks exact X/Z
  transport through a child module, dynamic X/Z function inputs, concurrent
  covers, and once-only side effects. All 18 focused four-state drivers, all
  43 IEEE A/B drivers, and the diagnostic coverage test pass.

- 2026-09-05: Completed call-site specialization for untyped property and
  sequence formals. Each use is width/type checked against its own actuals
  after parameter and interface elaboration; nested property-to-sequence and
  sequence-to-sequence forwarding keeps independently rebound automatic
  payload. Parameterized-interface `$bits` cases and the adjacent nested,
  ranged, first-match, and OpenTitan-style payload regressions pass.

- 2026-09-04: Replaced the former `$sampled`-in-`disable iff` rejection with a
  clocked sampled proxy for process-backed assertions. A sampled true value
  cancels all live attempts, while a pulse that starts and ends between two
  assertion clocks does not trigger cancellation. The executable regression
  checks one canceled liveness attempt, one ordinary completion, and one
  between-clock pulse that would fail if the implementation used the raw
  asynchronous expression.

- 2026-09-04: Revalidated the real-project gates after the ANSI net
  redeclaration, class-member NBA, four-state VPI, and force/release changes.
  Fastfwd was compiled from its original sources without compatibility copies;
  `tc001` and `tc0f1` passed in 1.06 s and 0.46 s. The focused OpenTitan TL-UL
  payload and sequence/liveness tests passed, and the AXI Matrix 2x2 K=2 model
  produced `{{19,22},{43,50}}`. AXI4 AVIP compiled in 22.67 s and completed the
  back-to-back write/read test in 226.95 s: 65/65 writes, 65/65 reads, and
  130/130 total transactions passed with no UVM error or fatal.

- 2026-09-04: Extended VPI force/release to preserve compiler-generated
  four-state X/Z masks. Forced reads now select the value, unknown mask, and Z
  mask together for packed variables, continuously driven nets, wide values,
  and fixed-unpacked elements. Protected reads of the underlying fixed-unpacked
  mask bypass force-read substitution, avoiding a self-referential mask update.
  Release restores a continuous driver immediately, while procedural storage
  retains the forced state until its next assignment. All 17 focused
  four-state drivers and 12 adjacent ordinary force/VPI-force drivers pass.

- 2026-09-04: Exposed compiler-generated four-state X/Z mask storage through VPI
  without adding the hidden masks as user-visible variables. Scalar, vector,
  binary, octal, hexadecimal, decimal, and integer access now preserves the
  standard `aval`/`bval` encoding for packed values, packed bit selections,
  wide values, and fixed-unpacked elements. Known writes clear both masks, while
  X/Z writes update them, and value-change callbacks compare masks as well as the
  ordinary payload so an X-to-Z transition is observable. The focused VPI test,
  adjacent four-state tests, existing VPI get/put/force tests, and Assertion VPI
  regression pass.

- 2026-09-04: Preserved source-order, lazy, once-only evaluation for side-effecting
  procedural four-state `case`, `casez`, `casex`, and `case inside` selectors and
  items. The generated match tree now captures ordinary values and X/Z masks at
  the exact item expression and bypasses the balanced pure-case grouping path,
  whose coarse group predicate would otherwise evaluate an impure item twice.
  Executable regressions cover earlier-match suppression, later-item traversal,
  impure four-state function results, short-circuiting, and each bit-vector
  system function as an item. The compiler Werror build, focused four-state
  tests, ordinary case call-count tests, and warning-message coverage pass.

- 2026-09-04: Extended exact four-state `$onehot`, `$onehot0`, `$countones`, and
  `$countbits` evaluation into `wait` conditions whose value, dynamic index, or
  control expression has side effects. Lifted value/index snapshots now remain
  inside the condition expression, so every scheduler re-evaluation refreshes
  the ordinary value and X/Z masks together instead of observing a stale
  pre-wait temporary or executing the source twice. All four executable wait
  forms, the adjacent dynamic four-state system-function suite, `$countbits`
  single-evaluation test, and warning-coverage distribution test pass. Impure
  procedural case-item expressions remain a separately tested Unsupported
  event-control/sensitivity forms remain an explicitly tested boundary.

- 2026-09-04: Corrected the lifetime check for nonblocking assignments to non-static
  class members. The object member has object storage and is a legal NBA target;
  it must not be rejected as an automatic stack variable. A two-object regression
  proves that each update is deferred and committed to the correct receiver.
  Verilator now also merges a matching module-body net redeclaration with its ANSI
  net port while retaining errors for variable/net conflicts and duplicate internal
  declarations. A fresh Fastfwd build uses the original `nprs_sram_agent.sv` and
  `ff_rob_ctrl.v` with no compatibility source copies. The clean build completes in
  39.17 s; `tc001` and `tc0f1` pass in 1.06 s and 0.46 s respectively, with zero UVM
  errors or fatals.

- 2026-09-04: Preserved the source arity and single-evaluation semantics of
  `$countbits`. The AST and runtime now carry one, two, or three real control
  expressions instead of cloning a missing control into unused operand slots.
  Immediate assertion truth conversion also applies exact four-state reduction
  semantics to multi-bit expressions. The focused four-state suite, all 44 IEEE
  A/B drivers, warning-message coverage, and project gates pass. AXI4 AVIP
  completed 65 writes and 65 reads with 130/130 transactions passing in 235.38 s.

- 2026-09-04: Implemented impure packed four-state function returns without
  changing SystemVerilog evaluation order. Each call captures the ordinary
  return plus X/Z masks in one expression-local operation; V3LiftExpr now gives
  every integral control-flow temporary matching mask storage under
  `--fourstate`, so conditional and short-circuit lowering transfers all three
  values together. V3Fork also rebinds shadow pointers when task ports and
  locals move into a detached dynamic assertion frame. A 65-bit executable
  test proves selected-arm-only execution, skipped `&&`/`||` operands, exact X
  versus Z results, per-call side-effect counts, and sampling after an automatic
  task has returned. The Werror compiler build and 23 adjacent four-state,
  procedural assertion, assertion-control, liveness, VPI, and OpenTitan payload
  drivers pass.

- 2026-09-04: Relaxed the four-state `$onehot`, `$onehot0`, and `$countones`
  lowering according to the purity of the derived unknown-mask expression,
  rather than rejecting every side effect in the source value. A two-state
  side-effecting subexpression now executes exactly once as part of the ordinary
  value while the independently derived X/Z mask remains pure. A positive test
  calls an impure function once in each system function and checks three total
  calls plus exact results for a mixed 1/0/X/Z vector. Dynamic part-select
  indices remain clean Unsupported because both value and mask need the index
  until a shared value/mask snapshot tuple is implemented. The Werror compiler
  build and all thirteen four-state regression drivers pass.

- 2026-09-03: Added an explicit `FIRST_ALL_TIES` policy to the common finite
  parallel endpoint producer and routed `first_match` over finite sequence
  `and`, `intersect`, and `within` through it. The scheduler now discards later
  endpoint times while publishing every match tied at the earliest time. Each
  endpoint snapshots its branch-local payload into a dedicated dynamic frame
  before starting the continuation; without that snapshot, a later overlapping
  attempt reset both observed payloads to zero. Exact tests retain two `and`
  products with payloads 31/47, two equal-window `intersect` realizations with
  payloads 11/17 while suppressing a later matching realization, three legal
  `within` placements with values 25/26/27, and three delayed implication
  continuations with values 28/29/30. The Werror compiler build and ten adjacent
  first-match, parallel-sequence, payload, range, and negative drivers pass.

- 2026-09-03: Corrected finite sequence-`or` under `first_match` to preserve all
  matches tied at the earliest endpoint, as required by IEEE 1800-2023 16.9.8.
  The previous implementation selected one tied branch by source order and
  silently lost both endpoint multiplicity and the other branch's local-variable
  valuation. Each tied branch now continues with its own automatic payload
  frame; an embedding implication with a delayed consequent launches one
  independent continuation per retained endpoint. A self-checking regression
  proves two same-cycle cover matches, two outer match-item calls, two delayed
  consequent evaluations, and the distinct payload values 31 and 47. The old
  compiler produced only one match. The Werror compiler build and six adjacent
  positive/negative first-match, sequence, property, local-payload, and
  suspending-match-item drivers pass.

- 2026-09-03: Extended single-clock `first_match` to a finite tree of
  fixed-linear sequence-`or` branches. The existing property-disjunction
  endpoint scheduler now supplies the earliest successful branch to the
  `first_match` continuation instead of creating another shape-specific loop.
  Endpoint match items execute before the outer item, later branches cannot
  execute zombie side effects, and the same lowering works at the assertion
  root and in overlapped implication antecedent and consequent positions. Exact
  cover counts and the ordered side-effect log `235689` exercise all three
  contexts. Finite winning branches now flow independent automatic locals;
  unbounded branches remain a clean Unsupported boundary. The Werror build and
  six adjacent positive/negative sequence, property, local-payload, and
  match-item drivers pass.

- 2026-09-03: Preserved X/Z masks through integral streaming concatenation.
  The value, unknown mask, and Z mask now undergo the same left- or right-stream
  permutation, including explicit slice sizes and packed values wider than 64
  bits. A new self-checking regression covers `{<<1}`, `{<<2}`, `{<<4}`, and
  `{>>}` with mixed X/Z input, an 8-bit round trip, a 65-bit round trip,
  immediate assertion action counts, and a concurrent cover action. It failed
  against the previous compiler because the mask path fell back to all-X. The
  Werror compiler build and the directly adjacent stream, dynamic-storage,
  unpacked-storage, and wide four-state regressions pass.

- 2026-09-03: Extended the process-owned single-clock `first_match` lowering to
  direct match items on a simple operand and on the prefix and endpoint of one
  finite or unbounded linear range. The ranged prefix may itself be an
  arbitrarily deep fixed `##0`/`##1` chain. Any fixed linear operand uses the
  common continuation lowerer, so every nested item
  executes at its own endpoint before the item attached to `first_match`. The
  common ranged prefix executes once at its own
  successful endpoint; failed range candidates execute no endpoint side
  effects; the earliest successful candidate executes its ordered items once,
  followed by the items attached to `first_match`. Automatic payload survives
  across the search, overlapping attempts remain independent, and `disable iff` cancels a suspended search without a later zombie match. Exact finite,
  unbounded, overlap, payload, side-effect-order, and cancellation tests pass,
  while deeper ranged endpoints and unbounded branching match-item shapes retain
  clean Unsupported diagnostics. The compiler Werror build and five adjacent
  positive/negative drivers pass.

- 2026-09-03: Added exact four-state mask propagation for integral power
  operators. Known signed/unsigned base and exponent combinations now remain
  known, while an X/Z in either operand makes the entire arithmetic result X.
  The strengthened dynamic four-state regression failed against the previous
  binary and now checks all four signedness combinations plus unknown base and
  exponent results. The compiler Werror build and five adjacent arithmetic and
  four-state drivers pass.

- 2026-09-03: Extended four-state shadow storage to one-dimensional associative
  arrays of packed integral elements. Integral, string, and four-state keys;
  missing-element default X; known X/Z writes and overwrites; unknown-key read
  fallback and write suppression; element and whole-array deletion; whole-array
  copy; automatic task input, output, inout, ref, and local-copy transport; class
  members; concurrent cover sampling; and assignment patterns with explicit keys
  plus `default` now keep value, unknown, and Z associative arrays synchronized.
  The compiler Werror build and 13 focused four-state and legacy associative-array
  regression drivers pass.

- 2026-09-03: Extended four-state shadow storage to one-dimensional queues of
  packed integral elements. Default-X and `$`-relative element access, known and
  unknown indexed reads/writes, `push_front`/`push_back`, `insert`, indexed and
  whole `delete`, and front/back `pop` now update value, unknown, and Z queues in
  lockstep. Pop synchronization covers four-state and two-state destinations as
  well as a discarded return value. A dedicated assertion/cover test checks
  exact X/Z identity and queue sizes after every mutation; the Werror compiler
  build passes.

- 2026-09-03: Extended four-state shadow storage to one-dimensional dynamic
  arrays of packed integral elements. `new[n]`, `new[n](source)`, shrinking,
  `delete`, known and unknown indexed reads/writes, default-X elements, X/Z
  identity, automatic task arguments and local copies, class members, and
  concurrent assertion sampling now keep the value, unknown, and Z queues synchronized.
  Aggregate sampled expressions are inspected before
  the scalar two-state fallback, preventing a sampled dynamic-array mask from
  collapsing into an invalid `0.at(index)` expression. The Werror compiler
  build and all 18 focused four-state regression drivers pass.

- 2026-09-03: Preserved exact Assertion VPI root-attempt identity through the
  recursive liveness-binary backend. Pending strong attempts now retain their
  original start time through end-of-simulation folding, publish one exact
  failure metric/callback outside the process-registry lock, and execute the
  user action without double-counting the same outcome. Inline and no-inline
  VPI tests distinguish three starts, two ordinary successes, and one EOS
  failure; the adjacent binary-liveness, kill, and strong-EOS tests pass.

- 2026-09-03: Normalized generated X/Z masks as unsigned two-state bit vectors
  across the 64-bit/wide boundary, eliminating invalid `VlWide` to `QData`
  casts from mixed-width four-state equality and system-function lowering.
  Four-state comparisons now lower their children first, so `$countbits`
  retains literal Z controls instead of accidentally counting an ordinary zero.
  A new executable test covers 64/65/128/129-bit equality, mixed widths,
  `$isunknown`, `$countones`, `$countbits`, automatic task formals, concurrent
  assertions, and cover; six adjacent four-state families also pass.

- 2026-09-03: Revalidated Stage 2/3 after fixed-unpacked four-state transport.
  The 39 IEEE A/B drivers pass, and all 160 matrix IDs are uniquely traceable
  from the matrix into test sources. The 25 focused `expect`, assertion-control,
  and Assertion VPI drivers also pass. Fastfwd builds in 44.42 s and its
  `tc001`/`tc0f1` simulations pass in 1.05/0.41 s with zero UVM errors/fatals;
  AXI Matrix builds in 2.86 s and simulates in 0.28 s; Pulpino receives the
  expected IEEE 19.5 diagnostic for enum bin value zero; and the native
  OpenTitan `tlul_assert.sv` checker lints with 23 assert, 9 assume, 18 cover,
  and 41 named-sequence declarations present after preprocessing. A newly
  generated AXI4 AVIP back-to-back write/read model builds in 26.01 s and
  completes 130/130 transactions in 230.74 s wall time (94.558 s CPU), below
  the 270 s gate.

- 2026-09-03: Completed the post-format Stage 2/3 targeted gate. All 306
  assertion/property/sequence/SVA/`expect`/checker regression drivers pass
  against the rebuilt Werror compiler, with zero failures. Eight
  post-format representatives covering fixed-unpacked and dynamic four-state
  values, recursive endpoint composition, `expect`, selective assertion
  control, Assertion VPI, linear multiclock handoff, and the OpenTitan TL-UL
  payload pattern also pass. Pylint reports no findings in the 138 modified or
  newly added Python test drivers. The repository-wide Python gate still has
  pre-existing findings outside this change, and repository `cppcheck` needs
  its known baseline diagnostics interpreted separately.

- 2026-09-03: Extended the four-state shadow representation to fixed unpacked
  arrays whose elements are packed integral values. One- and multi-dimensional
  element reads/writes, exact X/Z identity, unknown dynamic read indices,
  suppressed unknown-index writes, uninitialized elements, sampled `$past`,
  hierarchical unpacked input/output ports, automatic task/function input,
  output, inout and ref formals, automatic task locals, and detached procedural
  assertion frames have exact executable coverage. Aggregate automatic `CReset`
  now expands the shadow reset element-by-element instead of assigning a scalar
  mask to an unpacked array. Dynamic, associative, and queue storage remain
  outside this increment.

- 2026-09-03: Revalidated the SVA-focused regression after the sequence-`and`
  plus `s_eventually` and nonconsecutive cover-sequence routing fixes: 305/305
  drivers passed with two outer jobs in 8 minutes 50 seconds. The legacy
  followed-by `_bad` test now checks genuinely illegal use in a sequence
  declaration; legal nesting under property `implies`/`iff` remains covered by
  executable outcome tests.

- 2026-09-03: Preserved four-state truth for unary reduction `&`, `|`, and `^`.
  Reduction AND/OR now honor known controlling zero/one bits, while reduction
  XOR remains unknown whenever any input bit is X/Z. Exact assertion/cover
  counts exercise both controlling-known and unknown results.

- 2026-09-03: Added exact X/Z-mask propagation through replication and dynamic
  packed selects. An unknown select index now marks the entire selected value X,
  while a known index still preserves the selected bit's distinct X/Z mask. All
  six focused four-state and sampled-value drivers pass.

- 2026-09-03: Kept X/Z shadow storage coherent across packed bit- and part-select
  writes with constant or two-state dynamic indices. The same self-checking test
  now combines whole writes, an X bit write, a Z part write, and a dynamic Z bit
  write before checking exact case equality from an SVA cover property.

- 2026-09-03: Extended the same packed shadow representation to packed structs,
  unions, and multidimensional packed arrays. Member aliases, nested member
  writes, automatic task capture, and pure function returns retain exact X
  versus Z identity without adding compound runtime state.

- 2026-09-03: Made four-state dynamic-index writes atomic across value, unknown
  mask, and Z mask. A runtime-known logic index writes normally; an X/Z index
  guards out the original write as well as both shadows instead of corrupting an
  arbitrary payload-selected bit.

- 2026-09-03: Preserved runtime `directive_type` expressions through global,
  exact-list, and hierarchy-lowered `$assertcontrol`. Inline and no-inline
  hierarchy tests prove that the runtime mask filters only the requested
  directive kind. Selecting the statement's own empty scope is now a valid
  no-op instead of a false unresolved-scope error.

- 2026-09-03: Added process-owned binary outcome records for `implies`/`iff` whose
  operands are bounded or unbounded `eventually` and direct `until` variants.
  Each root attempt retains operand role, strong/weak EOS truth, and independent
  completion state. Reentrant task activations, overlap, `disable iff`, and
  `$assertkill` have executable action-count tests. Also corrected generated
  PExpr coroutine locals to live in block declaration lists, preventing stale
  `AstVarScope` links when an assertion-containing submodule is inlined.

- 2026-08-31: Added typed property/sequence formals and fixed AST-root formal
  substitution in both the NFA and PExpr inliners.

- 2026-08-31: Added process-keyed bounded `eventually` tracking with separate
  pre-window and eligible sets. Finite-window and strong/weak EOS tests pass.

- 2026-08-31: Fixed-delay linear sequence lowering inside `eventually` is under
  active verification; ranged and nonlinear nested sequences remain open.

- 2026-09-01: Corrected `$past` history variables to static lifetime so timed
  forks read the current sampled history after resuming instead of a spawn-time
  capture. The linear fixed-delay `eventually` regression now passes.

- 2026-09-01: Added finite boolean `eventually` NFA lowering, bound validation,
  and a clean unsupported boundary for process-valued `eventually` embedded in
  complex property expressions. The latter still requires the common dynamic
  outcome/attempt representation before it can be implemented correctly.

- 2026-09-01: Expanded final validation to include real-project SVA assets and
  a 100+ point official-standard-derived self-checking suite.

- 2026-09-01: Added direct finite `first_match` match-item lowering with a
  per-attempt payload frame, single-evaluation candidate caching, disable-epoch
  cancellation, and exact overlapping-attempt action counts.

- 2026-09-01: Added dynamic named-sequence instantiation for fixed-linear local
  capture, including fresh locals for repeated/nested call sites and transitive
  property-to-property-to-sequence ownership. Property declarations are now
  cloned before nested inlining so call sites cannot share generated locals.

- 2026-09-01: Added same-start sequence-`or` branch frames (including
  initialize-once property locals), direct implication-consequent
  `first_match`, and call-site sequence-local initialization. Delayed/general
  composite payload remains a clean Unsupported boundary. Invalid match-item
  tasks are diagnosed through transitive task calls without leaving malformed
  AST nodes.

- 2026-09-01: Implemented exact `[*0]` concatenation rules and nondegeneracy
  diagnostics from IEEE 1800-2023 16.9.2.1/16.12.22, plus unbounded goto and
  finite/unbounded nonconsecutive range endpoint lowering. Added deterministic
  cover-count tests rather than inheriting implementation-specific random fail
  counts.

- 2026-09-01: Added bounded recursive-property expansion for compile-time terminating
  local-formal recursion. Nested nonoverlapped implications now lower as one serial
  attempt process, and illegal unguarded, disabled, negated, and explicitly strong
  recursive forms receive IEEE 1800-2023 16.12.17 diagnostics.

- 2026-09-01: Preserved the `local` qualifier on assertion formals and capture
  sequence `local input` actuals in independent automatic attempt frames. Added
  declaration-scope cloning for constant and nonconstant formal defaults, plus
  gated and explicitly clocked `$past` history.

- 2026-09-01: Extended sequence-`or` attempt frames from same-start Boolean
  branches to finite fixed-linear branches. Match items on a multi-cycle branch
  now execute at that branch's endpoint, and simultaneous delayed/simple branch
  endpoints retain two outcomes and independent payload values. All 36 IEEE A/B
  drivers pass; AXI4 AVIP remains 130/130 in 245.45 s walltime (94.45 s CPU).

- 2026-09-01: Added executable `expect` statements with one blocking attempt,
  next-clocking-event start, pass/fail/vacuous outcomes, finite-range earliest
  match and exhaustion, post-Observed resumption, and independent automatic
  task arguments. General nonlinear property expressions retain a clean
  Unsupported boundary.

- 2026-09-01: Added sequence endpoint methods. `.triggered` reuses the internal
  cover-sequence endpoint event and retains its value through the current time
  slot. `.matched` publishes source endpoints in Reactive and consumes them at
  the first subsequent destination clock in Observed, so simultaneous source
  and destination events do not produce an early match. Dedicated executable
  tests cover pulse lifetime, empty sequences, cross-clock persistence, exact
  one-shot consumption, and the simultaneous-clock boundary.

- 2026-09-01: Added an executable project-derived regression for both
  sequence-local payload shapes in OpenTitan `tlul_assert`: fixed `##1`
  capture/compare and capture followed by `[->1] ##0`. Overlapping attempts,
  an arbitrary goto gap, and exact cover counts pass without shared locals.

- 2026-09-01: Added linear multiclock sequence/property lowering. `##0` and
  overlapped implication accept a simultaneous destination-clock tick, while
  `##1` and nonoverlapped implication wait for a strictly subsequent tick.
  Destination-clock flow continues through a fixed-delay tail; overlapping
  attempts retain independent sequence locals; `disable iff` prevents a
  suspended attempt from producing later match items or outcomes. Juxtaposed
  explicit clocks override left to right, illegal cross-clock `##2` is a user
  error, and unsupported nonlinear compositions are rejected without an
  internal error.

- 2026-09-01: Hardened multiclock lowering around clock-domain identity and
  precision. Strict handoffs compare global scheduler ticks, with a dedicated
  1 ps precision regression proving that 1.1 ns and 1.2 ns are distinct even
  when language-level `$time` rounds both to 1 ns. Implicit `$past`, `$rose`,
  `$fell`, and `$stable` in a destination-clock suffix now use that clock's
  sampled history. A named sequence's local-formal prologue is placed inside
  its effective semantic leading clock before the leading clock is hoisted.
  Finite ranged delays are enabled only for fixed-linear ordinary consequents;
  cover-sequence and antecedent endpoint multiplicity, ranged match-item
  payload, and nonlinear multiclock composition remain assigned to the planned
  endpoint-producer implementation. Thirteen focused regressions and all 39
  IEEE A/B drivers pass after these changes.

- 2026-09-01: Extended the dynamic multiclock path with unbounded first-success
  search for ordinary consequents, all-endpoint publication for finite ranged
  antecedents, and endpoint-preserving `sequence or` for cover sequences whose
  branches hand off to different clocks. Added exact action-count and endpoint-
  time regressions. Also fixed a general `V3Assert` optimization that could
  hoist an assertion-on guard out of an `AstFork` branch and violate the AST's
  required `fork -> begin` shape. All 39 IEEE A/B drivers still pass.

- 2026-09-01: Fixed `$assertkill` for process-backed `AstPExpr` attempts. Each
  controlled coroutine now has an RAII runtime registration, KILL disables all
  matching live processes outside the registry lock, and a launch-generation
  snapshot covers the interval before a fork branch registers. OFF continues
  to suppress only new attempts. The runtime dependency is compiled only for
  `VM_TIMING`, preserving `--no-timing` linkage. Dedicated kill, range-local,
  until, multiclock, and legacy assertion-control regressions pass.

- 2026-09-01: Preserved assertion-control level/list syntax through the AST and
  added one runtime `VlAssertionState` per assertion instance. Exact assertion
  lists and hierarchical scope lists are resolved after elaboration, with
  runtime levels 0/1/2 selecting the requested descendant depth. Relative and
  absolute paths, generated arrays, and controls originating in child modules
  have executable tests. Context-wide and selective controls share the same
  state, and selective KILL terminates only matching live PExpr processes.

- 2026-09-01: Connected global UNIQUE, UNIQUE0, and PRIORITY assertion-type
  controls to generated `unique if`, `unique0 if`, and `priority case` checks.
  Each runtime test executes the same violation once while disabled and once
  while enabled, with exactly one report proving that the type mask is active.
  Selective hierarchy control for these implicit checks remains open.

- 2026-09-01: Revalidated assertion-control changes against all 39 IEEE A/B
  drivers and the complete `t_assert_ctl*` group (61 focused drivers total).
  The hierarchy gate now runs both with normal inlining and with
  `--fno-inline`; each module definition is expanded through its real
  `AstVarScope` instances, so sibling instances and generated scopes retain
  distinct assertion-control state.
  AXI4 AVIP `axi4_back_to_back_write_read_test` completed 65 writes and 65
  reads with 130/130 passing in 250.93 s real time (97.49 s CPU), below the
  270 s performance gate.

- 2026-09-01: Added per-instance assertion-control state for implicit
  `unique`, `unique0`, and `priority` checks. Hierarchical selectors and
  assertion-type masks now control these checks independently in sibling
  instances, in both inlined and `--fno-inline` models. The regression checks
  exact time/instance/type multiplicity while allowing harmless report-order
  differences.

- 2026-09-01: Enabled fixed-length, single-endpoint sequence antecedents for
  `#-#` and `#=#`. Required sequence-step misses now produce non-vacuous
  followed-by failures; the right property starts at the endpoint or the next
  assertion clock respectively. Variable-length and endpoint-multiplying
  antecedents remain a clean Unsupported boundary. Also enabled exact and
  ranged goto repetition in named-sequence event controls; repeated event
  fires in one time slot intentionally collapse to the event's observable
  triggered state. The 39 IEEE A/B drivers, 22 assertion-control drivers, and
  three followed-by drivers pass (64 focused drivers, no internal errors).

- 2026-09-01: Accepted the IEEE sequence-declaration combination of local
  assertion variables followed by an explicit leading clock. The parser now
  retains both the declarations and `AstSClocked` body. An executable
  multiclock regression proves a sequence-local initializer runs on the
  sequence's semantic leading clock rather than the enclosing property clock.
  Five directly affected local, multiclock, sequence-event, and OpenTitan
  payload regressions pass. Current project gates also pass: Fastfwd `tc001`
  and `tc0f1`, AXI Matrix RTL/coverage, and AXI4 AVIP 65 writes plus 65 reads
  (130/130) in 246.24 s external wall time, below the 270 s limit. Pulpino
  continues to produce the expected IEEE 1800-2023 19.5 diagnostic for its
  illegal enum coverage bin.

- 2026-09-01: Added standard diagnostics around sequence endpoint methods.
  Applying `.triggered` or `.matched` to a sequence instance with an `input`
  or `inout` local-variable formal is now rejected under IEEE 1800-2023
  16.8.2, and `.matched` inside a sampled-value function is rejected under
  16.13.6. Legal endpoint methods retain their executable behavior. A method
  whose ordinary typed actual references an automatic task value remains a
  clean Unsupported boundary: supporting it requires a per-invocation dynamic
  monitor, not a module-shared event.

- 2026-09-01: Added process-backed temporal property `if`/`case` lowering for
  linear branches when an assertion has a pass action or the directive is a
  cover. Only the selected branch starts a continuation; a case with no
  matching item and no default produces an assertion-vacuous result and no
  cover endpoint. Exact tests cover unequal branch delays, a selected failure,
  two distinct attempts completing in one tick, every explicit case item, and
  a delayed default. The generated model remains compact (0.141 MB in the
  focused test). Negation complements each selected pass/fail/vacuous outcome;
  nonlinear branch bodies retain clean Unsupported diagnostics pending the
  general endpoint representation.

- 2026-09-01: Preserved vacuous versus nonvacuous pass outcomes for
  single-cycle implication assertions with action blocks. These assertions use
  the static NFA action split, so Boolean simplification cannot turn a vacuous
  success into a nonvacuous action and no coroutine is added. Both no-argument
  `$assertvacuousoff` and `$assertvacuousoff(0)` are checked on direct and named
  properties. Bounded `eventually` with a pass action remains on the
  per-attempt process path because overlapping completion multiplicity and weak
  EOS actions cannot be represented by a set-valued NFA. The directly related
  assert/property/sequence/SVA regression set closes at 254/254 after this
  ownership correction.

- 2026-09-01: Added per-invocation endpoint monitors for `.triggered` when an
  ordinary typed sequence formal receives an automatic task actual. The event,
  lifetime flag, and continuous sequence-start loop live in the task's dynamic
  frame; canonical `wait (seq(actual).triggered)` waits directly on that event,
  avoiding a global trigger that could dereference an inactive frame. Three
  concurrent calls prove independent argument/event state with exact hit and
  payload counts. Later checkpoints add automatic `.matched`, compound dynamic
  wait expressions, and multiple endpoint events in one wait. Function-context
  activation remains open.

- 2026-09-01: Implemented procedural concurrent assertions with an independent
  explicit/default property clock. Each execution of the containing
  `initial`/`always` statement now launches one detached attempt and captures
  automatic locals. Crucially, temporal bodies bypass module-shared NFA state;
  a focused regression distinguishes a one-cycle check from `|-> ##1` and
  proves three exact passes after the source local is overwritten. Inferred-
  clock procedural assertions retain their existing in-place/static fast path.
  The 39 IEEE A/B drivers pass after this ownership split.

- 2026-09-01: Accepted value-change clocking events in properties and sequence
  declarations. `@(clk)` now uses the scheduler's changed-event sensitivity
  instead of being rejected by an assertion-specific edge-only restriction.
  A focused executable regression proves exact counts for a direct property, a
  named sequence used as a property, and the same sequence used as an event
  control across six 0-to-1 and 1-to-0 changes. Time-zero activity is explicitly
  gated out so the test measures only the driven transitions.

- 2026-09-01: Implemented `$sampled(...)` in `disable iff` for process-backed
  unbounded `s_eventually`. A clocked proxy converts the sampled condition into
  a legal value-change trigger for the cancellation epoch. Each attempt checks
  that epoch after an event wait, exits without a pass/fail outcome when
  canceled, and still removes its process-keyed EOS record. The upgraded
  `t_property_disable_iff_unsup` regression cancels one attempt and requires a
  later independent attempt to pass exactly once. The complete 263-driver
  assert/property/sequence/SVA focused set passes after fixing declaration
  ordering for multiple eventually directives in one module.

- 2026-09-01: Added a common fixed-linear sequence-`and` plan for both ordinary
  and property-local assertions. Boolean checks from both operands are grouped
  by assertion-clock offset, so the shorter successful operand remains live
  until the longer endpoint while any false check rejects immediately. This
  avoids the static NFA done-latch's lost single-cycle rejection and avoids a
  nested `join_any` dynamic-frame lifetime hazard found during development.
  Exact tests cover three overlapping local-payload attempts plus immediate and
  delayed failures with and without locals. The 45-test SVA matrix/project
  focused regression passes.

- 2026-09-01: Extended per-invocation `.triggered` monitors from a direct wait
  to compound waits. Rather than creating a global sensitivity expression that
  dereferences an inactive automatic frame, the generated process waits on its
  invocation-local event and rechecks the complete condition in the endpoint
  time slot. A two-endpoint regression proves `&& gate` remains blocked on the
  first endpoint and completes exactly once on the second.

- 2026-09-01: Replaced module-shared done latches for a fixed-linear property
  conjunction of direct implications with one merged per-attempt schedule. The
  lowering accepts an arbitrarily nested conjunction tree rather than only one
  binary AST node.
  Both antecedents are captured independently at the attempt start; each active
  consequent can reject at its own check offset, while success is emitted only
  after the later endpoint. Exact tests cover all-vacuous and nonvacuous
  success, unequal endpoints, early and late rejection, and overlapping starts
  whose older pass and newer fail occur on the same assertion clock. The full
  265-driver assert/property/sequence/SVA focused set passes. A fresh AXI4 AVIP
  build took 21.845 s and its 65-write/65-read test completed 130/130 in
  224.49 s real time (93.441 s Verilator CPU), below the 270 s gate.

- 2026-09-01: Added nested expression inlining for unclocked, payload-free named
  properties, including formal substitution through multiple declaration
  levels. Clocked, disabled, strengthened, recursive, or property-local
  declarations remain on their semantic/dynamic paths rather than being
  flattened as ordinary expressions. The first executable composite test then
  exposed a separate OR bug: when alternatives exhausted at different times,
  the static NFA merge never produced failure. Fixed-linear OR consequents now
  use per-attempt branch state, pass on the first successful endpoint, and fail
  exactly once only after all branches resolve. Tests cover two- and
  three-branch nesting, unequal endpoints, all-fail, right-only success,
  nonoverlapped timing, cover actions, and nested named-property formals. The
  same per-attempt schedule now handles a bare top-level fixed-linear property
  OR, without changing cover-sequence endpoint enumeration. A simple
  implication antecedent match item is executed after its condition succeeds,
  so two overlapping attempts can carry different property-local values into
  the OR branches. The directly affected nine-test regression passes. The most
  recent fresh AXI4 AVIP checkpoint built in 21.941 s and completed 130/130 in
  223.67 s real time (92.606 s Verilator CPU).

- 2026-09-01: Unified EOS accounting for process-backed explicit-strong
  properties with the runtime assertion-process registry already used by
  selective `$assertkill`. A finalizer queries live processes for the exact
  assertion instance, so two overlapping fixed-linear OR attempts execute two
  failure actions while a killed pending attempt executes none. This fixed the
  SVA-126 regression without returning OR to the static NFA path whose
  all-branches-failed behavior is not multiplicity-safe. The current full
  assert/property/sequence/SVA targeted set passes 266/266.

- 2026-09-01: Extended the per-attempt property-OR schedule with simple finite
  ranged branches. Each candidate endpoint is evaluated once and remains
  independent from mandatory fixed checks; a false early candidate keeps its
  branch alive, while only the final false candidate exhausts it. An exact
  regression has two overlapping attempts complete through different range
  endpoints on the same tick (two pass actions) and two all-false ranges emit
  one failure only after the longer branch's last endpoint. The ten directly
  affected OR/range/multiplicity tests pass. A branch whose endpoint expansion
  exceeds `--assert-unroll-limit` now receives a clean Unsupported diagnostic;
  it cannot silently fall back to the set-valued NFA implementation.

- 2026-09-01: Added a bounded fixed-path expansion for property-local payload
  across nested finite ranges. The expanded endpoints feed the existing
  per-attempt property-OR scheduler, preserving a later endpoint when an
  earlier endpoint matches but its continuation fails. Two adjacent attempts
  retain independent captured values for ranges nested in either the prefix or
  endpoint of a fixed concatenation.

- 2026-09-01: Made every fixed property-OR/range path clone the enclosing
  attempt locals before evaluating ordered match items. A discriminating test
  writes one branch local before a sibling reads its own value on the same
  tick; shared storage would fail, while the branch-frame implementation gives
  two exact passes. Nested finite range endpoints now also carry their own
  match-item values into suffix checks. Unbounded repetition of payload-bearing
  variable endpoints remains a clean Unsupported boundary.

- 2026-09-01: Re-ran the OpenTitan `tlul_assert`-derived local/match-item gate
  after the branch-frame change; it passes at 24 ps with no assertion failure.
  Rebuilt and ran the AXI Matrix `matmul_2x2_k2_tb` project using the current
  compiler; the expected accumulator matrix was produced and simulation
  finished at 105 ps (`real 0.89 s`).

- 2026-09-01: Extended finite endpoint expansion through bounded consecutive
  repetition. Each repetition count generates the Cartesian product of fixed
  endpoint paths with an exact `##1` handoff, while both path count and total
  repeated sites are bounded by `--assert-unroll-limit`. The behavior test
  checks two overlapping property-local attempts, exact pass/fail counts, and
  completion-cycle sum. Unbounded payload-bearing multi-cycle repetition stays
  on a clean Unsupported boundary.

- 2026-09-01: Corrected finite range unroll accounting to use the inclusive
  endpoint count (`hi - lo + 1`). Nested Cartesian expansion now reports a
  dedicated `--assert-unroll-limit` diagnostic instead of falling through to a
  misleading assertion-local-variable message. A checked cumulative-offset
  preflight also rejects fixed schedules beyond 2,147,483,647 cycles before
  signed scheduling arithmetic can wrap.

- 2026-09-01: Made `disable iff` actively cancel registered PExpr attempts on
  its asynchronous rising edge. EOS accounting now ignores killed processes,
  so a strong attempt disabled between assertion clocks and followed by
  immediate end of simulation produces no phantom failure.

- 2026-09-01: Revalidated the final compiler with all 268
  assert/property/sequence/SVA-targeted regression drivers (268 PASS, 0 FAIL),
  Werror build, no-timing handling, and the five distribution/style gates.
  Fresh project results: Fastfwd built in 38.26 s and passed `tc001`/`tc0f1`
  in 1.80/0.40 s with zero UVM errors/fatals; AXI Matrix built in 2.41 s and
  produced the expected result in 0.36 s; AXI4 AVIP built in 21.84 s and its
  back-to-back write/read test completed 65 writes plus 65 reads, 130/130 pass,
  in 223.50 s real time (92.604 s Verilator CPU), below the 270 s hard gate.

- 2026-09-01: Extended `cover sequence` endpoint enumeration beyond the static
  set-valued NFA boundary. A wide Boolean range now runs as one automatic
  per-attempt coroutine, so `a ##[1:300] b` preserves every overlapping
  `(start,end)` match without generating 300 static branches. Nested bounded
  ranges use a bounded Cartesian endpoint expansion with one automatic
  coroutine frame per exact path; `a ##[1:2] (b ##[1:2] c)` equals the sum of
  its four exact paths. Exact, finite-ranged, and unbounded goto repetition
  cover forms likewise publish every qualifying occurrence. The generated C++
  for the wide-range test fell from about 1.99 MB to 1.02 MB, and its result
  matches an independent sampled-history oracle. Expansion beyond
  `--assert-unroll-limit` now has a dedicated `COVERIGN` diagnostic. Ten focused
  range/goto/payload/disable/control regressions plus cppstyle and whitespace
  checks pass.

- 2026-09-01: Added a per-attempt endpoint producer for direct unbounded
  nonconsecutive implication antecedents. After the minimum accepted occurrence,
  `[=m:$]` publishes both later occurrences and every trailing non-occurrence
  sample; `|=>` continuations remain detached so one endpoint cannot block the
  next. The former static NFA produced two pass actions where the independent
  per-start oracle expected one. Exact `|->` counts are pass/fail 1/13, exact
  `|=>` counts are 1/10, and lower bound two produces 0/4. Twelve focused tests,
  the Werror build, style checks, and all 269 current SVA-targeted drivers pass.

- 2026-09-01: Routed direct unbounded consecutive antecedents (`[*m:$]`, `[*]`,
  and `[+]`) to a per-attempt run-length producer. It consumes the attempt's
  start sample, publishes each endpoint at or above the lower bound, and
  terminates at the first false sample. The old NFA produced five pass actions
  where the controlled oracle expected one; exact lower-bound-two `|->` and
  `|=>` counts are pass/fail 1/2, lower bound three is 0/1, and `[+]` is 2/4.
  Runtime counting also removes the compile-time unroll limit from a direct
  25,700,000-cycle antecedent while retaining the diagnostic for standalone
  static endpoint expansion.
  Fourteen focused tests, style checks, and all 270 SVA-targeted drivers pass.

- 2026-09-01: Extended the same run-length producer to direct finite consecutive
  range antecedents. `[*m:n]` now publishes each endpoint from the lower through
  upper bound and stops immediately after the upper endpoint. The controlled
  `[*1:2]` oracle exposed three NFA pass actions instead of two; both `|->` and
  `|=>` now produce exact pass/fail 2/5. Sixteen focused repetition/range/control
  tests, style checks, and all 270 SVA-targeted drivers pass.

- 2026-09-01: Extended the occurrence/trailing-window producers to finite goto
  and nonconsecutive range antecedents. `[->m:n]` stops after publishing the
  upper occurrence; `[=m:n]` continues publishing trailing false samples at the
  upper count and terminates on the next occurrence. The controlled goto pass
  count changed from the NFA's 5 to the oracle's 1, and nonconsecutive from 2
  to 1. Eighteen focused tests, style checks, and all 270 SVA-targeted drivers
  pass.

- 2026-09-02: Routed direct exact `[*n]`, `[->n]`, and `[=n]` antecedents through
  the same process-owned producers as their ranged forms. Exact repetition has
  no maximum AST child, which first exposed a null maximum dereference in the
  consecutive lowerer and a classifier omission in the nonconsecutive path.
  Both are fixed, the legacy CRC test now checks independently derived
  all-endpoint failure-tick counts 47/48/43, and the exact-change targeted set
  passes 270/270.

- 2026-09-02: Added per-candidate automatic frames to direct finite and
  unbounded ranged antecedents with payload. Prefix locals are copied into each
  endpoint frame, successful endpoint match items update only that frame, and
  detached fixed-linear `|->`/`|=>` consequents retain their endpoint value
  after later candidates run. A function match item proves false candidates do
  not execute side effects; an asynchronous `disable iff` proves an unbounded
  producer cannot resume after cancellation. The new behavioral regression and
  the complete 271-driver targeted set pass, together with Werror and style
  checks.

- 2026-09-02: Extended the endpoint-frame model to direct exact, finite-ranged,
  and unbounded `[*]`, `[->]`, and `[=]` antecedents. Each successful repeated
  operand executes its match items before publishing; every accepted endpoint
  then copies the current attempt payload into an automatic child frame. The
  child may run a fixed-linear multi-cycle `|->`/`|=>` consequent while the
  producer continues updating its own payload. Exact/ranged/unbounded
  occurrence tests distinguish independent snapshots, and `disable iff`
  cancels later nonconsecutive trailing endpoints. Sixteen focused tests and
  the complete 273-driver targeted set pass with the Werror build.

- 2026-09-02: Added `first_match` with match items as an implication antecedent.
  The earliest finite-range endpoint executes its ordered match items once and
  continues into an overlapped or nonoverlapped fixed-linear consequent in the
  same automatic attempt frame. Two overlapping starts select one shared-cycle
  endpoint each, preserve property-initializer payload values 1 and 2, and
  produce exactly two cover hits and two nonvacuous assertion passes; a later
  legal endpoint is discarded. Twelve focused first-match/local/range tests
  pass with the Werror build.

- 2026-09-02: Extended the attempt-owned `first_match` search to an unbounded
  upper range. The lower bound is honored before endpoint evaluation, a
  successful candidate terminates the search, and `disable iff` prevents a
  canceled search from executing later match items or starting its consequence.
  The focused test selects cycle 7 from a cycle-4 start, preserves the captured
  origin, and produces exactly one cover and one nonvacuous assertion outcome.

- 2026-09-02: Added finite variable-length `within` lowering on the dynamic
  endpoint path. Each outer length owns one schedule branch; later endpoint-token
  work generalized this first version so every matching inner realization and
  placement remains distinct. Ordinary properties still consume the earliest
  successful endpoint, while cover sequences publish every composite match. An
  initial static-NFA prototype was rejected after a small test
  expanded generated state equations to about 32 GB; the process schedule
  compiles the strengthened regression using about 16 MB. Exact tests cover
  direct cover, same-tick multiplicity, `|->`, `|=>`, exhaustion failure,
  `disable iff`, and `--assert-unroll-limit`.

- 2026-09-02: Generalized the finite `within` schedule from a fixed pass/fail
  consumer into an endpoint-continuation producer. A variable-length `within`
  may now be an implication or followed-by antecedent: every outer endpoint
  starts a detached `|->`, `|=>`, `#-#`, or `#=#` consequence, while ordinary
  properties retain earliest-success behavior and cover sequences retain all
  endpoints. Mixed pass/fail counts, two nonoverlapped passes, property-local
  snapshots, cover multiplicity, exhaustion, and disable of an already-started
  delayed child all have exact checks.

- 2026-09-02: Extended the same producer model to direct finite ranged
  followed-by antecedents, including a fixed-linear outer implication. This
  exposed a region-lifetime bug independent of followed-by: every
  `AstAwaitObserved` was marked as a deferred immediate assertion report, so a
  producer resuming for a later endpoint flushed and killed an earlier SVA
  endpoint child. `AstAwaitObserved` now records whether it is a true deferred
  immediate report; SVA/expect region handoffs are not flushable reports. The
  two `#=#` children now both complete, while the deferred-assertion flush
  regressions still pass.

- 2026-09-02: Routed fixed-linear sequence-`or` antecedents through the shared
  implication/followed-by endpoint continuation path. Each branch owns an
  automatic coroutine frame, same-tick branches retain multiplicity, unequal
  endpoints apply `#=#` independently, and all-branch exhaustion produces one
  nonvacuous followed-by failure. The first implementation exposed module-shared
  delay state across overlapping attempts. Compiler-generated immediate-start
  `fork...join` branches are now taskified and may safely capture a parent local
  by `ref`; asynchronous `join_any`/`join_none` retain their lifetime checks.
  Exact tests cover pass/fail counts, completion-cycle sum, nested gating, and
  branch-local property payload.

- 2026-09-02: Preserved the semantic endpoint clock on every fixed-linear
  sequence-`or` branch. An unclocked `#=#` consequent previously inherited the
  assertion's common leading clock, so branches ending on `clk1` and `clk2`
  both waited forever for `clk0`. Consequent lowering now runs per branch with
  that branch's endpoint domain. The multiclock oracle completes exactly twice
  on the next `clk1`/`clk2` edges (time sum 16), and eight adjacent multiclock,
  handoff, followed-by, and timeprecision tests pass.

- 2026-09-02: Enabled direct unbounded ranged antecedents for `#-#` and `#=#`.
  They reuse the all-endpoint process producer, while an operator-specific EOS
  finalizer turns each still-live followed-by attempt into one nonvacuous
  failure action. The exact regression leaves two overlapped and one
  nonoverlapped attempt pending, observes 2/1 EOS actions, and proves an
  asynchronously disabled attempt is absent. Ten adjacent followed-by,
  strong/EOS, kill, range-payload, within, and first-match tests pass; the
  complete current SVA-targeted set passes 277/277.

- 2026-09-02: Allowed an unbounded inner range in `within` when the enclosing
  outer sequence has a finite maximum endpoint. Length analysis retains the
  inner lower bound and caps its realizations independently for each outer
  window; no unbounded process is generated. Exact tests cover one fixed outer
  endpoint, two ranged outer endpoints, property exhaustion, asynchronous
  cancellation, and all-endpoint consumption by both `|=>` and `#=#`. The
  complete current SVA-targeted set passes 277/277 on this checkpoint.

- 2026-09-02: Added the standard `clocking_event` argument syntax for `$rose`,
  `$fell`, `$stable`, and `$changed`, while retaining the historical bare
  expression extension. The executable oracle distinguishes the current
  property-clock sample from the strictly prior explicit-clock sample, including
  default history and simultaneous current/history events. It also covers a
  named clocking block, procedural use, and the standard empty trailing
  argument, which infers the containing property clock. The Werror build,
  focused clock/history tests, and all 278 current SVA-targeted drivers pass.

- 2026-09-02: Corrected the four-state formulas used when lowering sampled
  value-change functions. `$stable` uses case equality, while `$rose` and
  `$fell` use the IEEE case-inequality/case-equality pairs so their result is
  always two-state. A structural AssertPre regression locks those operators in.
  Its executable X-transition oracle remains intentionally unmet because
  `--fourstate` still emits ordinary `CData` storage and collapses X/Z; this is
  recorded as a runtime value-model blocker rather than a false semantic pass.

- 2026-09-02: Routed finite multi-endpoint sequences used directly as
  properties through the process-backed endpoint scheduler. The static NFA
  previously merged branch rejects and produced an implementation-dependent
  failure count. Each evaluation attempt now emits at most one pass on its
  first successful endpoint or one failure after all paths exhaust. The
  consecutive-repetition regression contains an independent sampled-history
  oracle: 96 completed starts give 31 passes and 65 failures, including nine
  starts with two matches that still execute the property pass action once.

- 2026-09-02: Added bounded endpoint expansion for finite consecutive
  repetition whose operand is itself a fixed multi-cycle sequence. Direct
  properties, implication antecedents/consequents, and cover sequences use
  separate consumers: property attempts resolve once, antecedent endpoints
  start independent consequents, and cover retains every endpoint. The exact
  test observes two overlapping antecedent successes, one first-success
  consequent action despite two legal endpoints, two direct-property passes,
  three cover hits, and two independent property-local payload attempts.
  Expansion is bounded by `--assert-unroll-limit`; unbounded multi-cycle
  repetition remains a clean Unsupported boundary.

- 2026-09-02: Added branch-private match-item payload to finite-window
  `within`. Every realized inner/outer placement owns an automatic copy of the
  property locals, evaluates its candidate once, and executes ordered match
  items only after that candidate succeeds. Direct properties and implication
  consequents retain first-success outcome semantics; cover sequences and
  implication/followed-by antecedents publish every successful placement with
  its own payload. Exact tests observe three match-item calls with payload sums
  4 and 19 for direct/consequent use, and three antecedent outcomes carrying
  values 11, 12, and 11. Illegal sibling reads and blocked flow-out after both
  operands assign now produce user diagnostics naming the source variable.

- 2026-09-02: Generalized the finite parallel-sequence scheduler to support
  `intersect` with fixed or finite-ranged operands that share realizable end
  points. Each operand owns a branch-private automatic frame and evaluates its
  candidate once before ordered match items. Direct properties and consequents
  resolve on first success, while cover sequences and antecedents retain every
  common endpoint and its payload. Exact tests distinguish one direct outcome,
  two cover endpoints, two antecedent continuations, a losing branch whose
  successful match item still executes, and fixed payload capture. Sibling-read
  and blocked flow-out violations receive IEEE 1800-2023 16.10 diagnostics;
  excessive expansion and unsupported side-effect topology fail cleanly.

- 2026-09-02: Added finite match-item sequence-`and` to the shared parallel
  scheduler. Each operand is evaluated once per linear endpoint path; a
  coordinator pairs endpoint tokens and completes at their later tick. This
  avoids multiplying match-item side effects by the Cartesian endpoint count.
  A two-by-two ranged cover publishes four matches while each operand item runs
  exactly twice. Direct and consequent consumers resolve once, antecedents
  retain every pair with flowing payload, and overlapping starts retain private
  locals. Local-flow violations, unbounded topology, and excessive expansion
  receive clean diagnostics rather than entering the static NFA.

- 2026-09-02: Added a runtime endpoint producer for unbounded repetition of a
  fixed-linear multi-cycle operand. Direct properties and implication
  consequents stop at their first legal `[*M:$]` endpoint; implication
  antecedents and cover sequences continue publishing every endpoint until an
  operand rejects or the attempt is canceled. The producer saturates its
  threshold counter, snapshots automatic property-local payload for each
  detached consequence, and retains exact overlapping-attempt multiplicity.
  The executable oracle checks 3 direct completions, 6 antecedent and cover
  endpoints, 6 payload continuations, late rejection, `|=>` timing, and
  asynchronous `disable iff`. Direct assertion and cover-property consumers
  also accept a finite-range operand by expanding only the exact-minimum paths.
  A variable-endpoint operand used by an antecedent or cover sequence remains
  the next general branching-producer boundary because those consumers need
  every later endpoint.

- 2026-09-02: Closed that variable-endpoint repetition boundary with a
  queue-backed worklist producer. Each live path token carries its due clock,
  continuation state, repetition count, and a copy of every attempt local.
  Finite ranged operands under `[*M:$]` now retain same-tick duplicate endpoints,
  mixed consequent outcomes, all cover-sequence endpoints, payload snapshots,
  and asynchronous cancellation without merging tokens into NFA bits.

- 2026-09-02: Generalized finite `within`, `and`, and `intersect` operands to
  multiple finite range sites. Duplicate path lengths remain distinct. Exact
  oracles observe 13 legal `within` placements, twelve `and` endpoint pairs,
  and four equal-window `intersect` pairs while source match items execute once
  per operand path. Endpoint-limit analysis now returns separate valid,
  exceeded, and unsupported states, so a topology larger than
  `--assert-unroll-limit` cannot silently fall through as an unknown shape.

- 2026-09-02: Replaced the bounded parallel scheduler's operator-specific
  right-thread/left-list branch record with an explicit endpoint token carrying
  completion offset, participant-thread identity, and the local-variable source
  map. This preserves repeated same-tick endpoint identity and is the base for
  recursive nonlinear composition. The Werror build and eight focused
  positive, diagnostic, unbounded-repetition, and limit regressions pass.

- 2026-09-02: Generalized that token producer to recursively nested finite
  `and`/`intersect` trees. Leaf paths execute once, composite nodes combine
  endpoint tokens without replaying source match items, and local flow is
  validated at every nesting level. Exact mixed-topology antecedent tests retain
  2 and 4 endpoint-local consequences with payload sums 53 and 106. A disjoint
  visible-side-effect `intersect` now runs both source threads and reports
  exhaustion without an internal error. Recursive expansion-limit diagnostics,
  Werror builds, and ten focused positive/negative regressions pass.

- 2026-09-02: Revalidated the common PExpr lifecycle on the recursive producer.
  An asynchronous `disable iff` cancels a pending nested attempt before any
  endpoint side effect, then a recovered attempt publishes exactly two results.
  Two suspended `strong` nested attempts execute exactly two user EOS actions;
  the existing selective and detached-child `$assertkill` gates also pass.

- 2026-09-02: Preserved simultaneous static-NFA implication failures without
  replaying two reject edges from the same attempt. Required-step and terminal
  rejects are combined only when their sequence positions prove distinct;
  `throughout` and abort-reject paths retain one outcome per attempt. Replay now
  shares `disable iff`'s current-level and generation cancellation, including a
  pulse entirely between assertion clocks. Fixed-sequence expansions provide
  independent multiplicity oracles for `throughout`, and a three-attempt guard
  drop checks exact action count. The Werror build and the complete 282-driver
  assert/property/sequence/SVA targeted set pass.

- 2026-09-02: Added a queue-backed suffix coordinator for direct finite- and
  unbounded-upper nonconsecutive repetition. Every accepted occurrence and
  trailing repetition endpoint snapshots its automatic property locals before
  starting the fixed-linear suffix. Assertion properties consume their first
  successful endpoint and fail once only after the producer and all pending
  tokens exhaust; cover sequences publish every successful endpoint. Exact
  tests distinguish overlapping attempts, closing occurrences, `|->`/`|=>`,
  `##0`, asynchronous `disable iff`, match-item order, same-tick token
  multiplicity, and private payload values.

- 2026-09-02: Generalized that coordinator to finite-ranged suffix delays and
  finite sequence-`or` suffixes. Range offsets and disjunction branches form
  distinct token identities, including duplicate completions on one assertion
  clock. Width/branch expansion is bounded by `--assert-unroll-limit`; a width
  or branch count equal to the limit runs, while the next larger shape receives
  a dedicated clean Unsupported diagnostic. Werror builds, focused NFA,
  repetition, sequence composition, assertion-control tests, and the complete
  283-driver assert/property/sequence/SVA targeted set pass with no internal
  errors.

- 2026-09-02: Extended process-backed `eventually`/`s_eventually` bodies from a
  single fixed-delay sequence to finite ranged-delay realizations, finite
  consecutive repetition, and sequence `or`. Each realization is gated by its
  own legal start window, so a shorter path cannot match by starting outside
  the enclosing eventually interval. Expansion is bounded by
  `--assert-unroll-limit`. The EOS finalizer now consumes only assertion-clock
  outcomes: a value change after the last assertion clock cannot turn a live
  strong attempt into a success, while an incomplete weak attempt still
  succeeds.

- 2026-09-02: Routed finite nonlinear `expect` statements through the common
  process endpoint lowerers instead of rejecting them before normal property
  classification. Sequence `or`, `and`, finite repetition, finite-window
  `within`, and common-window `intersect` now block from the next property clock
  through the Observed-region outcome. Exact tests cover first-success timing,
  later composite endpoints, all-branch exhaustion, one action per statement,
  and independent automatic task arguments.

- 2026-09-02: Added an executable checker-level SVA gate with two independent
  checker instances. Property locals and named-sequence locals survive ranged
  endpoints and overlapping starts; default clocking/default disable and exact
  assert/cover actions match the module-level semantics. This closes the
  checker-contained-assertion item without claiming support for unrelated
  checker declaration features that still have their own diagnostics.

- 2026-09-02: Moved Assertion VPI metadata registration out of generated
  time-zero `initial` actions and into the generated symbol-table constructor.
  Sparse netlist metadata retains the assertion state and user scope through
  dead-code elimination, then registers each handle after the VPI scope
  hierarchy is constructed. A VPI startup routine now discovers all immediate
  and concurrent handles before the first `eval()` and verifies that their
  counters are still zero. Inline and no-inline/split-constructor regressions
  pass; assertion callbacks remain a separate attempt-lifecycle task.

- 2026-09-02: Implemented the control half of `vpi_register_assertion_cb`.
  The simulation context owns callback registrations by assertion instance and
  dispatches outside runtime locks, so a callback may reenter VPI safely. All
  eleven per-assertion lock/unlock, enable/disable/kill, and action-control
  reasons carry the current simulation time, a stable assertion handle, and
  user data. `vpi_remove_cb` unregisters while `vpi_release_handle` leaves a
  persistent callback active. Inline and no-inline/split regressions exercise
  every reason. Attempt outcome callbacks remain gated on explicit attempt
  identity rather than being approximated from aggregate counters.

- 2026-09-02: Added explicit Assertion VPI attempt tokens for immediate,
  direct concurrent, and process-backed PExpr assertions. Each enabled
  evaluation emits `cbAssertionStart`; its exact token, including the start
  simulation time, is captured in the automatic PExpr coroutine frame and is
  returned with success, failure, or vacuous-success. Disabled evaluations
  emit their separate callback without creating a live attempt. The VPI
  regression correlates overlapping delayed attempts with their original
  start time and checks exact direct/immediate/dynamic counts in both inline
  and no-inline split builds. With `--vpi`, payload-free fixed-linear assertions
  that would otherwise use the static NFA are routed through the same
  identity-preserving process backend; a two-attempt `|-> ##2` test correlates
  one success and one failure with their distinct start times. Ordinary builds
  retain the static NFA fast path. More complex NFA-only topologies record a
  negative lifecycle capability and reject those callback registrations instead
  of fabricating attempt data from aggregate bits.

- 2026-09-02: Completed the executable Assertion VPI reset and clock-step subset
  for process-backed attempts. Step mode is selected by assertion handle and
  anticipated start time before an attempt begins; each real assertion-clock
  transition reports its exact source/destination state and success/failure.
  Reentrant attempts to change an already-started token receive a warning.
  Assertion reset, `$assertkill`, and asynchronous `disable iff` terminate the
  selected live token and discard its pending step callbacks. Exact inline and
  no-inline regressions cover ordinary completion and all three cancellation
  paths. Matched-expression handles and static-NFA attempt identity remain the
  explicit next API boundary.

- 2026-09-02: Extended root property `if`/`case` selection from fixed-linear
  branch bodies to the existing finite endpoint producers. A selected branch
  may contain sequence `or`, sequence `and`, finite `within`/`intersect`, or
  finite multi-cycle repetition while retaining automatic property locals.
  Complex property-control trees are deferred before static NFA construction,
  so fail-only assertions no longer merge endpoint rejects while pass-action
  and cover directives use a different attempt model. The exact regression
  checks two local-payload if completions, complete OR exhaustion, finite-and,
  two case endpoints, and recursive selection; the existing property-control,
  if/case, range, and parallel-sequence regressions also pass.

- 2026-09-03: Made the finite nonlinear property-control dispatcher accept an
  explicit success continuation. An outer or delayed implication can now pass
  its exact action/lifecycle continuation through a selected finite sequence
  `or`, `and`, `intersect`, `within`, or repetition branch; branch exhaustion
  still produces one failure only after all candidate endpoints reject. The
  destination-clock path carries its semantic clock into every common endpoint
  scheduler instead of allowing an internal cycle delay to fall back to the
  assertion's source clock. Exact multiclock tests cover overlapped and strict
  nonoverlapped handoff, destination-clock `$past`, pass/fail/cover counts, and
  case-selected `and`, `intersect`, `within`, and multi-cycle repetition.

- 2026-09-03: Extended the same destination-clock property-control path to
  procedural `expect`. Exact tests prove that a selected sequence-`or` endpoint
  and a strict-handoff sequence-`and` endpoint block their callers through the
  destination Observed region and return at times 106 and 118 respectively.

- 2026-09-03: Generalized finite property-control success delivery into a
  sequence continuation. A selected `if`/`case` branch may now complete a
  fixed-delay sequence prefix and start the enclosing suffix from that exact
  endpoint. Exact assert and cover tests distinguish a one-cycle true branch,
  a zero-cycle false branch, a case branch, and a final-suffix rejection. The
  obsolete unsupported-diagnostic cases were removed only after these runtime
  checks passed.

- 2026-09-03: Added a process-owned abort race around finite multi-cycle
  repetition properties, both around the complete property and in the common
  implication-consequent position. Asynchronous aborts resolve between assertion clocks;
  synchronous aborts wait for the semantic property clock; a body endpoint and
  abort condition in the same time step use abort precedence without allowing
  both branches to publish. The race shares one automatic resolution flag and
  `disable iff` cancels both suspended branches. A fired abort now produces a
  vacuous outcome, while a normally completed body keeps its original
  vacuous/nonvacuous classification; leading `not` flips only truth. This also
  covers fixed-linear sequence/boolean bodies, and the focused
  abort/disable/repetition/strong/control/sampled regression set passes with the
  process-path counts matching the recorded commercial-simulator reference.

- 2026-09-03: Extended finite endpoint planning to carry `throughout` guards
  through parallel sequence composition. Each expanded path checks the guard
  on every sampled tick, including the final endpoint, so a finite `throughout`
  operand can participate in `intersect` without falling back to a set-valued
  NFA merge. The new exact pass/fail regression and the existing standalone
  `throughout`, variable-window `intersect`, payload, and nested-composite
  regressions pass.

- 2026-09-03: Implemented the IEEE default sampled value for insufficient
  `$past` history in direct `$isunknown($past(...))` under `--fourstate`. A
  parallel validity pipeline advances under the same gate as the value history,
  so an uninitialized `logic`, a declaration initializer expression, a
  two-state variable, and a driven net select their distinct 16.5.1 defaults
  until enough samples exist. Eleven focused sampled-value tests and all 39
  IEEE A/B drivers pass. Valid sampled X/Z values still require a value-plus-
  unknown-mask runtime representation.

- 2026-09-03: Revalidated the project gates after the sampled-history change.
  Fastfwd's 48 generated assertions passed `tc001`/`tc0f1` in 1.39/0.43 s;
  AXI Matrix and the OpenTitan TL-UL payload extraction passed; AXI4 AVIP
  completed 130/130 transactions in 237.16 s, below the 270 s gate.

- 2026-09-03: Extended the common property-`implies` NFA path from fail-only
  assertions to exact pass and cover outcomes, and from bounded Boolean
  `eventually` to fixed-linear right sequences. A false left property is a
  nonvacuous success, not an ordinary `|->` vacuous antecedent miss. Separate
  handlers retain two outcomes when an older right-property attempt succeeds on
  the same tick as the current false-left attempt. The executable regression
  runs with `$assertvacuousoff`, checks pass/cover counts of two for both right-
  operand families, and the ten adjacent implication/eventually/vacuity/property
  tests pass. Temporal left operands and temporal `iff` remain on the explicit
  outcome-record work item.

- 2026-09-03: Confirmed the usage-driven ordering for the remaining work.
  Common single-clock semantics, four-state sampled values, and real-project
  acceptance remain ahead of general nonlinear multi-clock composition and
  uncommon sequence-method combinations. The supported linear cross-clock and
  `.triggered`/`.matched` subsets remain mandatory regression gates while those
  generalizations are deferred.

- 2026-09-03: Revalidated the current tree after the property-`implies` change.
  All 290 assertion/property/sequence/SVA regression drivers passed. Fresh
  project builds also passed: Fastfwd `tc001`/`tc0f1` completed with zero UVM
  errors or fatals in 2.30/0.42 s, AXI Matrix completed in 0.25 s, and the
  OpenTitan TL-UL sequence-local/match-item extraction passed. AXI4 AVIP built
  in 24 s and completed `axi4_back_to_back_write_read_test` with 130/130
  transactions in 238.46 s, below the 270 s performance gate.

- 2026-09-03: Promoted the compile-time-constant part of four-state assertion
  truth from an unsupported diagnostic to executable behavior. Under
  `--fourstate`, a folded X/Z assertion predicate is made false before
  `V3Unknown` can resolve it according to `--x-assign`; a folded X/Z
  `disable iff` predicate is likewise false and does not cancel the attempt.
  The SVA-006/SVA-020 regression deliberately uses `--x-assign 1` and checks
  exact counts for 1/0/X/Z immediate truth, logical versus case equality,
  constant `$isunknown`, unknown implication antecedent vacuity, unknown
  consequent failure, zero-hit cover, and concurrent disable behavior. The
  compiler Werror build and directly adjacent four-state/immediate/core tests
  pass.

- 2026-09-03: Added the first dynamic-Z storage slice. Four-state shadow
  variables are now established before tristate lowering, so a procedural
  assignment of a Z constant to a packed module variable updates value,
  unknown, and Z state instead of becoming a persistent net driver. True nets
  retain the existing tristate-resolution path. Exact tests distinguish X from
  Z with case equality and preserve both through sampled history and
  `$stable`/`$changed`/`$rose`/`$fell`. The Werror build and fourteen focused
  four-state, tristate, sampled-value, immediate, and property tests pass.

- 2026-09-03: Preserved four-state result types for logical, reduction, and
  relational operators under `--fourstate`, preventing the constant pass from
  folding dynamic `$isunknown` expressions before shadow-mask lowering. Added
  exact mask transfer for `!`, `&&`, `||`, multi-bit conditional truth,
  integral arithmetic, unary negation, and relational comparisons. The
  enhanced test distinguishes controlling-value truth (`X && 0`, `X || 1`),
  genuinely unknown logical results, known arithmetic values, and unknown
  arithmetic/comparison results. The Werror build and all fourteen adjacent
  four-state, tristate, sampled-value, and property regressions pass.

- 2026-09-03: Added exact four-state mask transfer for logical, arithmetic, and
  signed shifts. A known shift amount moves X and Z masks with the value; an
  unknown shift amount makes the whole result X. Executable checks cover left,
  logical-right, and signed arithmetic-right shifts, including sign-bit Z
  extension after assignment into a signed result.

- 2026-09-03: Implemented dynamic four-state wildcard equality and `inside`
  matching. RHS X/Z bits are ignored, a cared LHS X/Z bit produces X unless a
  different cared bit supplies a controlling known mismatch, and `!=?`
  preserves the same unknown condition while inverting known outcomes. The
  enhanced SVA test and six existing wildcard/inside regressions pass after a
  Werror compiler build.

- 2026-09-03: Added a hidden unknown/Z-mask ABI for internal automatic
  task/function packed input formals and automatic task locals. Positional and
  named calls now transport X/Z independently of the ordinary two-state value;
  assignment shadows and detached assertion frames preserve that payload after
  the task returns. Compiler-generated comparisons are marked as already
  shadowed and use a known-value cast, preventing duplicate lowering across the
  two pre-fork preparation passes. Exact tests cover module-variable and
  constant actuals, local copies, nested function calls, `$isunknown`, and
  `===` distinction of X and Z. The Werror build and nine adjacent sampled,
  local-attempt, assertion-control, abort, and OpenTitan payload regressions
  pass.

- 2026-09-03: Generalized temporal property `implies`/`iff` from the earlier
  single-cycle-left subset to two process-owned operand outcomes. Fixed-linear
  sequences, linear implication/followed-by properties, property `not`, and
  recursively nested supported binary properties retain independent state for
  overlapping and reentrant attempts. Exact tests cover pass/fail/cover,
  vacuous inner outcomes, same-tick resolution, and asynchronous cancellation.

- 2026-09-03: Extended the internal four-state task/function mask ABI through
  packed output, inout, ref, and const-ref ports. Hidden mask actuals now obey
  the source port's lvalue direction, and sampled const-ref calls bind to the
  sampled backing variable instead of producing a late task-lowering error.
  The enhanced dynamic four-state test and seven directly adjacent property,
  sampled-value, control, local-payload, and OpenTitan extraction regressions
  pass after a Werror compiler build.

- 2026-09-03: Added a packed four-state return ABI for pure internal functions.
  Each call is hoisted exactly once and supplies its ordinary value plus hidden
  X/Z output masks to a call-site-owned temporary triple; automatic assertion
  frames keep that triple in their dynamic scope. Exact tests cover X and Z
  constants, dynamic X/Z inputs, two calls in one expression, nested and
  no-argument functions, and overlapping automatic task activations. An
  impure four-state-return function now receives a stable Unsupported
  diagnostic instead of silently losing X/Z. The Werror build and ten directly
  adjacent SVA/four-state/control/project regressions pass.

- 2026-09-03: Added exact four-state lowering for ordinary procedural `case`,
  `casez`, and `casex`. Generated match predicates compare the ordinary payload
  independently from X/Z masks, retain source priority and uniqueness metadata,
  and use the correct bilateral wildcard rules for `casez`/`casex`. A persistent
  AST marker prevents the second four-state preparation pass from recursively
  expanding the compiler-generated case. A dedicated test distinguishes X, Z,
  known values, multiple items, wildcards, and default selection; its negative
  companion gives stable Unsupported diagnostics for four-state `case inside`
  and impure case-item expressions. The compiler Werror build, four focused
  four-state tests, six adjacent legacy case tests, and the AST dump regression
  pass.

- 2026-09-03: Carried packed four-state masks across ordinary module hierarchy.
  Every packed input/output connection now receives hidden X/Z mask pins which
  V3Inst lowers beside the visible value pin; the public top-level API remains
  two-state and supplies known masks. An exact parent-to-child-to-parent test
  proves that `4'b10xz` reaches child SVA case equality and `$isunknown`, then
  returns through a variable output without losing X versus Z. The compiler
  Werror build and all ten `--fourstate` regression drivers pass.

- 2026-09-03: Implemented exact dynamic X/Z semantics for `$onehot`, `$onehot0`,
  `$countones`, and `$countbits`. The lowering counts known zero/one states and
  distinct X/Z masks, including dynamic four-state control arguments, while
  marking each system-function result as known so immediate assertion unknown
  guards do not reject it. Impure four-state source expressions receive stable
  Unsupported diagnostics. The compiler Werror build, positive and negative
  focused tests, and all twelve `--fourstate` regression drivers pass.

- 2026-09-03: Implemented per-invocation procedural concurrent assertions in
  non-static class methods. Each object activation keeps its own automatic
  assertion payload and samples true object members in the Preponed region via
  the dynamic trigger scheduler; Active-region writes at the same edge cannot
  corrupt the captured value. Under `--fourstate`, class instance members and
  static class members now retain independent value/X/Z storage through direct
  access and pure method returns. Function-call purity also accounts for actual
  arguments connected to output/inout/ref formals, preventing dead-code
  elimination from removing a call whose ordinary return is unused but whose
  X/Z-mask outputs are observed. Exact two-object, same-edge, X/Z, VPI inline,
  VPI no-inline, and adjacent dynamic-event regressions pass. The complete
  focused `assert`/`prop`/`property`/`sequence`/`sva` set then passed 314/314.

- 2026-09-03: Added a process-owned implementation for bounded `always[m:n]`
  and `s_always[m:n]` with fixed-linear sequence or single-outcome implication
  operands. Every window tick starts an independent inner evaluation; the
  outer attempt publishes one aggregate failure or one pass with the correct
  vacuous/nonvacuous classification. Strong and weak unfinished windows now
  execute one EOS action per root attempt. Runtime assertion-process accounting
  groups registered fork children under that root, fixing a discovered
  fourfold EOS overcount without weakening `$assertkill`. Direct
  eventually/until operands can also participate in property `and` and `or`,
  including short-circuit and all strong/weak EOS combinations. The Werror
  compiler build, warn-coverage distribution test, new exact behavior/EOS
  tests, and the complete focused set pass 318/318 after updating the two
  negative goldens whose direct `until or boolean` case is now supported.

- 2026-09-03: Generalized liveness property connectives from one binary level to
  recursively nested `and`/`or`/`implies`/`iff` outcome trees. Generated code
  retains one shared root record plus integer child-node identities, avoiding
  custom-type temporary duplication in dynamic fork frames. Runtime ordinary
  outcomes propagate upward with short-circuiting, while EOS recursively folds
  unresolved strong/weak leaves and publishes exactly one root action. Exact
  tests cover all four connective kinds, nested pass/fail, nested `not`, and six
  mixed-polarity EOS trees;
  all directly adjacent liveness, assertion-control, and root-count tests pass.

- 2026-09-03: Strengthened the usage-driven project gates without modifying
  third-party source. The actual OpenTitan `tlul_assert` source was explicitly
  opted into its standard assertion path with `-UVERILATOR`; preprocessing
  retained 23 asserts, 9 assumes, 18 covers, and 41 named sequences, and both
  Device and Host parameterizations passed lint. Its focused runtime regression
  now checks exact local-payload, goto, `##1 $changed`, reset-cancellation, and
  generated-final outcomes, including the final-check suppression plusarg.
  The AXI Matrix-derived aggregate regression now has exact stable/changed,
  backpressure, `$past`, `$rose`, `$fell`, and nonoverlapped aggregate outcome
  counts. The real `matmul_2x2_k2_tb` also rebuilt in 2.71 s and produced the
  expected matrix at 105 ps (0.68 s external runtime). General nonlinear
  multiclock composition and uncommon sequence-method combinations remain at
  the end of the implementation order. All 43 IEEE A/B drivers pass, and the
  test sources trace every matrix ID from SVA-001 through SVA-160. Six focused
  recursive-liveness, strong-EOS, `$assertkill`, procedural-assertion, and
  inline/no-inline Assertion VPI drivers also pass.

- 2026-09-03: Added a reusable dynamically loaded Assertion VPI metrics
  regression plugin. It filters assertion objects by hierarchy substring and
  enforces exact object counts plus minimum nonvacuous outcomes and maximum
  failures at end of simulation. Fastfwd was rebuilt from its recorded source
  list with the current compiler, `--assert`, and `--vpi`; all 48 generated
  `assert_issq_wren_no_ovlp` objects were active. `tc001` recorded 72,925
  nonvacuous successes from 1,612,848 attempts, and `tc0f1` recorded 42,854
  nonvacuous successes from 1,030,416 attempts, with zero assertion failures
  and zero UVM errors/fatals in both cases. This proves the project gate is not
  passing only through vacuity. A fresh assertion-enabled AXI4 AVIP build took
  26.29 s; `axi4_back_to_back_write_read_test` then completed 65 writes and 65
  reads with 130/130 passing, zero UVM errors/fatals or ID mismatch messages,
  and 231.12 s external wall time (94.717 s Verilator CPU), below the 270 s
  hard gate.

- 2026-09-03: Implemented exact four-state lowering for procedural
  `case (...) inside`. Item X/Z bits are asymmetric wildcards; selector X/Z in
  a cared position cannot match, and a range comparison that evaluates to X is
  treated as no match before ordinary source-order case selection. The
  implementation shares the wildcard-known predicate with `==?`, rather than
  relying on the two-state case optimizer. Exact wildcard, range, default, and
  assertion-fed behavior passes together with the ordinary case/casez/casex,
  legacy case-inside, inside-operator, and negative impure-item regressions.
  Four-state `case matches` remains a separate pattern-matching feature.

- 2026-09-04: Implemented exact four-state sensitivity and procedural event-control
  signatures. Each signature carries known payload plus X and Z masks for change
  detection and low-bit known-zero/known-one predicates for the IEEE edge table.
  This distinguishes X-to-Z changes, X/Z-to-known edges, and known-to-X/Z edges
  without exposing the encoded representation to user code. Packed four-state
  function returns and the supported bit-vector system functions participate in
  the same mechanism; expression-local lifting ensures an impure index or control
  is evaluated once per scheduler evaluation rather than once for value, unknown,
  and Z derivation. The Werror compiler build, exact `always` and procedural-wait
  oracle, and all 36 four-state/sensitivity/edge regression drivers pass.

- 2026-09-04: Extended followed-by endpoint composition in two common single-clock
  directions. Exact/ranged/unbounded goto and nonconsecutive occurrence streams may
  now traverse a finite fixed-linear suffix before publishing every `#-#`/`#=#`
  endpoint; each suffix token carries an independent property-local payload into its
  consequent. Finite consecutive repetition of a fixed multi-cycle operand is also
  expanded into independent followed-by antecedent paths, including a fixed-linear
  outer implication gate, ranged repetition with mixed consequent outcomes, and
  nonoverlapped timing from the final repeated-operand endpoint. A Werror compiler
  build, the new exact behavior checks, the negative diagnostic golden, and warning
  coverage pass; variable-length `throughout` followed-by remains a clean Unsupported
  boundary for the later general nonlinear endpoint composer.

- 2026-09-04: Extended the finite consecutive-repetition followed-by path across an
  additional fixed-linear suffix. Exact and ranged repetition counts now expand into
  independent antecedent processes; each process completes its suffix before `#-#` or
  `#=#`, executes its own consequence, and owns a branch-private property-local frame.
  Exact tests distinguish two legal endpoints, payload captured by each repetition
  length, aggregate rejection when no path completes, a fixed outer implication gate,
  and nonoverlapped timing. A low `--assert-unroll-limit` produces a dedicated clean
  Unsupported diagnostic. The focused behavior, adjacent followed-by/repetition,
  diagnostic golden, and warning-coverage regressions pass.

- 2026-09-04: Generalized the fixed property-outcome combiner so a single-outcome
  followed-by property may participate in property `or` and `and`, in addition to
  the existing `implies` and `iff` support. The dynamic combiner now implements the
  operator-specific decisive outcome and final truth table instead of reusing
  implication logic. Reentrant automatic arguments exercise left/right pass and
  fail ordering, both `#-#` and `#=#`, early short-circuit, and all-fail/all-pass
  completion. Pure sequence `or`/`and` remains on its endpoint backend, and the
  adjacent sequence-payload, liveness-binary, diagnostic, and warning-coverage
  regressions pass. Multi-endpoint followed-by operands retain a clean Unsupported
  boundary until their property-level outcome-reduction semantics are implemented.

- 2026-09-05: Procedural concurrent assertions with an explicit clock now snapshot
  externally declared automatic values when the assertion statement executes, rather
  than reading a reused task or block variable at the later assertion clock. Under
  `--fourstate`, activation-owned packed and fixed-unpacked snapshots receive matching
  unknown and Z shadow storage whether the assertion is in a module procedure or a
  nested automatic task block. This preserves exact X versus Z after the caller mutates
  or releases its source value. Four-state Boolean normalization now leaves temporal
  implication/sequence/process nodes structurally visible to the assertion lowerer and
  normalizes only their Boolean leaves. The three direct packed/unpacked/explicit-clock
  reproducers, nine adjacent procedural/class/VPI/kill/liveness regressions, all 29
  focused four-state drivers, all 345 focused SVA drivers, and warning-message coverage
  pass. This closes the discovered assertion-activation boundary; it does not remove
  the experimental status of the broader four-state language model.

- 2026-09-05: Removed the hard `--fourstate` plus `--hierarchical` exclusion and
  implemented packed-logic X/Z transport across the hierarchical Verilation boundary.
  Compiler-generated shadow variables remain private to the model; generated
  SystemVerilog wrappers use ordinary `logic` ports and the standard DPI
  `svLogicVecVal` aval/bval representation. The protected child reconstructs its
  value/unknown/Z tuple on input and packs the same tuple on output. A new executable
  regression checks exact X versus Z and `$isunknown` in both the child and parent
  assertions. All 31 four-state-named drivers, three ordinary hierarchical drivers,
  all 345 focused SVA drivers, and warning-message coverage pass. The global
  `--fourstate` FUTURE warning remains because nested dynamic/unpacked containers,
  complex tristate expressions, non-VPI top-level X/Z injection, DPI open arrays,
  dynamically sized DPI compounds, and other language-wide operators are still
  outside the verified contract.

- 2026-09-07: Extended an unbounded `first_match` search through a fixed linear
  multi-cycle suffix with nested sequence match items. Each eligible range endpoint
  starts a bounded suffix token carrying its own due tick, state, and complete copy of
  the property-local payload; FIFO endpoint processing selects the earliest success
  without sharing values between overlapping root attempts. Exact tests cover a failed
  first candidate followed by success, adjacent overlapping attempts, direct cover and
  assert actions, implication antecedent/consequent use, lower bound zero, and
  asynchronous `disable iff` cancellation with recovery. A goto-repetition suffix has
  an explicit negative regression and remains a clean Unsupported boundary rather than
  entering the fixed-state lowerer.

- 2026-09-07: Routed `guard throughout endpoint[->N]` implication consequences
  through one process-owned occurrence search per root attempt. This fixes the static
  NFA state merge that collapsed two adjacent requests waiting for the same endpoint
  into one pass action. The executable project-derived oracle covers ordinary success,
  a guard drop before ready, two overlapping roots with independently captured values
  11 and 22, same-tick completion, and asynchronous disable cancellation followed by
  recovery. The existing fixed/ranged `throughout` NFA tests and goto repetition tests
  remain on their compact paths and pass unchanged.

- 2026-09-07: Added the project-derived `first_match(a ##[N:$] b) |=> ##[L:H] c`
  path. The earliest unbounded antecedent endpoint now feeds one bounded consequent
  search while preserving property-local payload and overlapping root multiplicity.
  Bare and match-item-bearing `first_match` antecedents share the same ownership path;
  a ranged consequence match item executes only after its selected endpoint succeeds.
