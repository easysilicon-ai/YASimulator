<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# SVA Implementation Gap Audit

This is a read-only audit of the SVA implementation and regression suite at
commit `a70be274f` plus the uncommitted SVA work visible on 2026-09-01. The
working tree was changing while this audit was prepared, so entries marked
"in progress" must be rechecked against the final diff.

The status labels deliberately distinguish parsing from semantics:

- **Supported**: a lowering/runtime path and an executable semantic regression
  exist for the stated subset.
- **Partial**: useful forms work, but legal IEEE forms, composition, attempt
  multiplicity, or end-of-simulation behavior are incomplete.
- **Open**: there is no complete implementation path.
- **Risk**: code may be accepted but silently produce the wrong number/value of
  outcomes, or an unsupported shape can escape into a pass that assumes it was
  already lowered.

This file is an implementation audit, not a claim of IEEE 1800 conformance.

> **Historical baseline:** The tables near the start of this file preserve the
> 2026-09-01 gap snapshot. Many of those gaps were closed by the dated
> checkpoints appended below. Use `SVA_SUPPORT_PLAN.md` as the authoritative
> current capability/status ledger; use this file for design rationale and
> development history.

## Executive summary

The branch has a substantial single-clock SVA engine. `V3AssertNfa` handles a
large payload-free subset with compact static state, while `V3AssertPre` uses
process/coroutine lowering for liveness constructs that need independent live
attempts. Immediate/deferred assertions, common sampled-value functions,
implication, fixed/ranged delays, several repetition forms, abort operators,
cover property/sequence, default clocking/disable, and a subset of assertion
control all have executable regressions.

The principal blocker to complete Stage 2 is not parser coverage. It is the lack
of a general per-attempt record carrying identity, local-variable payload,
branch/endpoint identity, and outcome state. Static NFA vertices mostly store a
bit or a delay-ring bit per age. That is efficient for payload-free truth, but it
cannot represent two simultaneous attempts at the same state with different
local values or all endpoints that must independently execute an action.

The principal remaining blockers to Stage 3 are the incomplete four-state
storage/operator contract and a smaller set of procedural/API semantics.
General nonlinear clock handoff and uncommon sequence-method combinations are
intentionally scheduled last. Assertion VPI is no
longer absent: the current tree has static objects, hierarchy/iteration,
statistics, selective control, all control callbacks, and exact lifecycle
callbacks for immediate, direct concurrent, and process-backed PExpr
assertions. Static set-valued NFA assertions still lack root-attempt identity,
so lifecycle callback registration is deliberately rejected for that backend
instead of reporting inexact data. Assertion reset and step callbacks remain
open.

## Stage 2 audit: complex single-clock semantics

| Area | Status | Current supported subset | Gap or failure risk | Reusable regressions |
|---|---|---|---|---|
| Named property/sequence calls and formals | Partial, broad | Named calls are inlined. Untyped, ordinary typed, and `property`/`sequence` typed formals have tests. Root-expression formal substitution was added in both lowering paths. Unclocked, payload-free named properties can now be nested inside composite expressions, including formal forwarding through multiple declaration levels. | `local` property/sequence ports and some formal/default combinations retain dynamic or unsupported boundaries. Clocked, disabled, explicitly strengthened, recursive, and property-local nested declarations cannot be flattened as ordinary expressions; they require their dedicated clock-flow/attempt semantics. | `t_property_named`, `t_property_nested_composite`, `t_property_untyped`, `t_property_arg_type`, `t_sequence_ref`, `t_property_var_unsup` |
| Dynamic attempt identity and payload | In progress | Process identity is used by unbounded `s_eventually` and related PExpr bookkeeping. Fixed-linear dynamic paths now allocate independent automatic frames for tested property/sequence locals, match items, and composite AND/OR outcomes; overlapping attempts and same-tick mixed outcomes have exact tests. Some NFA delay rings preserve one live bit per age, and failure-count logic replays simultaneous failures. | There is no general endpoint/attempt record shared by every operator. Ranged/repeated branch payload and nonlinear merge vertices can still erase branch identity or multiplicity, so unsupported topology must remain off the static NFA path. | `t_property_nfa_counts`, `t_property_local_var_delay`, `t_property_local_var_range`, `t_property_nested_composite`, `t_property_sexpr_multi` |
| Property-local variables and match items | Partial, broad | Fixed-linear implication, direct and nested finite ranges, direct finite/unbounded ranged antecedents, bounded consecutive repetition of finite endpoint paths, finite and unbounded repetition of fixed-linear or finite variable-endpoint multi-cycle operands, finite-window `within`, first-match, named-sequence, composite conjunction, and antecedent-capture/disjunction paths use per-attempt automatic payload. Every expanded fixed endpoint path clones its locals before ordered match-item execution; overlapping attempts and same-tick duplicate endpoints retain independent values. A queue-backed producer stores one due/state/count/local record for each live path under unbounded repetition. | Arbitrary nonlinear side-effect merges, unbounded nested composition, and nonlinear/multiclock operand graphs still require the general recursive endpoint producer. Static/module-shared storage is not a valid fallback. | `t_property_local_var_delay`, `t_property_local_var_range`, `t_property_local_var_nested_range`, `t_assert_multicycle_rep`, `t_assert_multicycle_rep_unbounded`, `t_property_range_antecedent_payload`, `t_property_cons_antecedent_payload`, `t_property_occurrence_antecedent_payload`, `t_property_local_var_and`, `t_property_nested_composite`, `t_sequence_local_var`, `t_sequence_within_range` |
| Fixed/ranged cycle delay | Partial, broad | Fixed delays, bounded ranges, large-delay ring lowering, several nested shapes, and finite variable-length `within` are supported. The latter uses a bounded process schedule rather than expanding placement alternatives into NFA state equations. | Unbounded/ranged combinations still have topology-specific restrictions. Delay rings represent presence by age, not attempt multiplicity or payload. Some range forms are rejected inside `and`, `intersect`, nonlinear cover sequences, and local-variable consequents. | `t_property_sexpr`, `t_property_sexpr_range_delay`, `t_sequence_within_range`, `t_property_delay_large`, `t_property_nfa_edge_shapes`, `t_property_nfa_edge_perf` |
| Implication and followed-by | Partial, broad | Overlapped/non-overlapped implication, vacuity counts, sequence antecedents in supported NFA shapes, abort composition, and `#-#`/`#=#` with Boolean, fixed-length, fixed-linear sequence-`or`, direct finite/unbounded-ranged, or finite variable-length `within` antecedents have executable regressions. Every finite multi-endpoint antecedent starts an independent consequent; antecedent exhaustion is a nonvacuous followed-by failure, endpoint payload survives delayed `#=#` evaluation, and every unbounded pending start executes its user failure action at EOS unless canceled. Property `implies` additionally supports a pure single-cycle left operand with a bounded Boolean `eventually` or fixed-linear right operand; its false-left success is nonvacuous and same-tick pass/cover multiplicity is preserved. | Other nonlinear followed-by antecedents remain unsupported because they need general endpoint composition. Followed-by nested under property `iff`, `implies`, or `or`, temporal-left `implies`, temporal `iff`, and Assertion VPI lifecycle for these property connectives still require explicit operand outcome records. | `t_assert_implication`, `t_assert_implication_coverage`, `t_property_imply_delay`, `t_property_implies_eventually`, `t_prop_followed_by`, `t_prop_followed_by_sequence`, `t_prop_followed_by_unbounded`, `t_prop_followed_by_bad`, `t_sequence_within_range`, `t_property_abort_implication` |
| Consecutive repetition `[*]` | Partial, broad | Exact positive counts, finite ranges, unbounded ranges, `[*]`, and `[+]` have executable Boolean coverage. A direct finite `[*m:n]` sequence property uses branch-private endpoint paths with one existential outcome per evaluation attempt; the executable history oracle checks 31 successes and 65 exhausted starts while nine successful starts contain two endpoints. Direct `[*m:n]` and `[*m:$]` implication antecedents use per-attempt run-length producers, publish every consecutive endpoint for `|->` and `|=>`, terminate on the first failed sample, and stop after a finite upper endpoint. A successful single-cycle operand may update attempt-local payload; every endpoint copies it before a fixed-linear consequent starts. Finite repetition whose operand is a fixed multi-cycle sequence uses process-backed path expansion. Its unbounded counterpart uses a saturating runtime producer for fixed-linear operands: direct properties and consequents consume the first legal endpoint, while antecedents and cover sequences publish every later endpoint with an independent payload snapshot until rejection or cancellation. Direct assertion and cover-property consumers also accept a finite-range operand through exact-minimum expansion. | An all-endpoint unbounded repetition whose multi-cycle operand itself has multiple endpoints still requires a branching producer. Endpoint-path and repeated-site growth for finite expansion remain guarded by `--assert-unroll-limit`. | `t_assert_consec_rep`, `t_assert_multicycle_rep`, `t_assert_multicycle_rep_unbounded`, `t_assert_consec_rep_unbounded_antecedent`, `t_property_cons_antecedent_payload`, `t_assert_consec_rep_large`, `t_assert_consec_rep_bad`, `t_assert_consec_rep_unsup`, `t_assert_consec_rep_unroll_limit_bad`, `t_property_local_var_nested_range` |
| Goto repetition `[->]` | Partial, broad | Positive single counts and bounded positive ranges have executable tests. Bare cover sequences and direct finite/unbounded range implication antecedents use per-attempt endpoint producers; exact `|->`/`|=>` action counts are checked against per-start occurrence oracles and finite producers terminate at the upper occurrence. Exact/ranged/unbounded single-cycle operands execute match items on occurrences and copy payload independently into fixed-linear consequents. | Zero count/minimum forms are rejected. General repeated multi-cycle operands and nested unbounded compositions are not complete. | `t_assert_goto_rep`, `t_assert_goto_rep_unbounded`, `t_property_occurrence_antecedent_payload`, `t_assert_rep_bad_count`, `t_assert_rep_range_zero_min_unsup` |
| Nonconsecutive repetition `[=]` | Partial, broad | Exact, finite-range, unbounded-range, and zero-minimum concatenation forms have executable endpoint-count tests. Bare cover sequences and direct finite/unbounded range implication antecedents use per-attempt endpoint producers; after the lower bound, both occurrences and trailing non-occurrences publish independent outcomes for `|->` and `|=>`. A finite upper count retains trailing false endpoints and terminates at the next occurrence. Match items execute only on occurrences; occurrence and trailing endpoints copy the current payload into fixed-linear consequents. | Multi-cycle repeated operands and nested unbounded composition remain open. | `t_assert_nonconsec_rep`, `t_assert_nonconsec_rep_unbounded`, `t_property_occurrence_antecedent_payload`, `t_sva_ieee_a_nonconsec_unsup`, `t_sva_ieee_a_repeat_unsup`, `t_assert_rep_bad_count` |
| Sequence/property `or` | Partial, broad | Boolean and many temporal forms are supported. Cover-sequence endpoint enumeration preserves selected branch multiplicity. Fixed-linear property `or` uses per-attempt branch state both as a direct implication consequent and as a bare top-level property. Finite ranged-delay paths enumerate candidate endpoints, retaining early-success, exact all-branches-exhausted failure, same-tick overlapping attempt multiplicity, and branch-private ordered match items. Arbitrary binary nesting, unequal endpoints, nonoverlapped timing, cover actions, and antecedent match-item payload capture are also tested. An oversized ranged branch is rejected cleanly at `--assert-unroll-limit` instead of falling back to set-valued NFA lowering. | Repeated payload-bearing endpoints and nonlinear outcome composition still need general endpoint records. A plain set-valued merge cannot preserve branch resolution or arbitrary multiplicity. | `t_sequence_bool_ops`, `t_property_nfa_composites`, `t_property_local_var_nested_range`, `t_property_nested_composite`, `t_property_nfa_msgs_unsup`, `t_sva_ieee_b_seq_or_unsup` |
| Sequence/property `and` | Partial, broad | Boolean and fixed-length sequence conjunctions are supported. Finite fixed/ranged sequence operands with match items use independent operand threads and explicit endpoint tokens that pair every legal endpoint at the later completion tick. Finite `and` and `intersect` operands may nest recursively; a mixed nested antecedent retains two endpoint-local consequences with payload sum 53. Multiple range sites preserve duplicate paths: a four-path operand paired with a three-path operand produces twelve cover endpoints while the source items run only four and three times. Direct/consequent first-success, antecedent payload flow, losing-peer side effects, overlapping attempt isolation, recursive sibling-read diagnostics, and blocked both-written flow-out are executable. | Unbounded match-item operands, nested `within`, multiclock sequence conjunction, and ranged or multi-endpoint property-conjunction operands remain clean Unsupported boundaries. Static NFA conjunction remains limited to shapes whose set-valued state cannot lose attempt identity or multiplicity. | `t_sequence_bool_ops`, `t_sequence_and_payload`, `t_sequence_and_local_bad`, `t_sequence_and_limit_unsup`, `t_property_local_var_and`, `t_property_nfa_composites`, `t_property_and_implications`, `t_property_nfa_msgs_unsup` |
| `intersect` | Partial, broad | Boolean/fixed-length operands, unequal never-match detection, and fixed or finite-ranged operands with common realizable windows are supported. Match-item-bearing finite branches use the explicit-token scheduler; finite `and`/`intersect` operands may nest recursively. A 1/2/1 endpoint-multiplicity operand intersected with a one-per-offset operand publishes exactly four composite matches while its source paths execute four and three times; a nested `and` carries four endpoint-local consequences with payload sum 106. Disjoint visible-side-effect operands still execute their source items and then deliver exhaustion. Cross-operand reads and blocked flow-out after both operands write are diagnosed recursively per IEEE 1800-2023 16.10. | Unbounded, nested-`within`, and multiclock operands remain clean Unsupported boundaries. Expansion is guarded by `--assert-unroll-limit`; arbitrary mixed unbounded composition still needs the runtime worklist producer. | `t_sequence_intersect`, `t_sequence_intersect_varlen`, `t_sequence_intersect_nevermatch`, `t_sequence_intersect_payload`, `t_sequence_intersect_local_bad`, `t_sequence_intersect_limit_unsup`, `t_sequence_intersect_range_unsup` |
| `within` | Partial, broad | Fixed-length inner/outer sequences remain on the static path. Finite operands may contain multiple range sites; the bounded per-attempt producer retains duplicate linear realizations and every legal inner placement as a distinct endpoint token. An unbounded inner range is also supported when a finite outer maximum truncates all relevant lengths. Match-item-bearing placements own independent automatic frames. Direct assert/cover, cover-sequence all-endpoint behavior, `|->`/`|=>` and `#-#`/`#=#` antecedents, exhaustion outcome, delayed endpoint-local continuation, ordered match items, local-flow diagnostics, and `disable iff` cancellation are executable. | An unbounded outer operand, nested nonlinear match-item topology, and multiclock operands remain unsupported. Expansion is guarded by `--assert-unroll-limit`, whose analyzer now distinguishes valid, exceeded, and unsupported endpoint shapes. | `t_sequence_within`, `t_sequence_within_range`, `t_sequence_within_local_bad`, `t_sequence_within_range_unsup` |
| `throughout` | Partial, broad | A temporal guard is attached to fixed/ranged NFA states, including count-focused tests. The common `antecedent |-> guard throughout endpoint[->N]` form uses one process per root attempt: the guard is checked at every eligible sample including the occurrence endpoint, exact goto counts and same-tick completion work, and asynchronous disable cancels the waiting attempt. Adjacent starts retain independent pass/fail outcomes and property-local payload through endpoint match items. | More complex variable-length operands, nested nonlinear composition, multiclock operands, and the broader four-state storage boundary remain incomplete. | `t_assert_throughout_goto`, `t_sequence_sexpr_throughout`, `t_property_nfa_throughout_count`, `t_assert_goto_rep` |
| `first_match` | Partial, broad | Finite and unbounded single-range first-match with ordered match items use an automatic earliest-endpoint search as a direct property, implication consequent, or implication antecedent. An open range may feed a fixed linear multi-cycle suffix with nested match items; one attempt-owned token queue retains every candidate state and local payload until the earliest suffix endpoint wins. Antecedent selection carries property-local payload into fixed-linear or one-level finite-ranged `|->`/`|=>` consequents, preserves overlapping multiplicity, honors lower bounds and asynchronous `disable iff`, and discards later candidates. Ranged consequence endpoint match items execute only for the selected successful endpoint. | Unbounded branching, goto/nonconsecutive, and other variable-endpoint suffixes plus general nonlinear first-match operands remain unsupported. Payload-free first-match still relies on the static endpoint topology where selection is not externally observable. | `t_sequence_first_match`, `t_first_match_unbounded_suffix`, `t_first_match_ranged_consequent`, `t_sva_ieee_b_seq`, `t_sva_ieee_b_pre_unsup`, `t_sva_ieee_b_seq_unsup`, `t_property_first_match_antecedent_payload`, `t_property_first_match_unbounded_antecedent`, `t_sva_ieee_b_local` |
| Multiple simultaneous endpoints | Partial, broad | Process-backed cover sequence `or`, fixed-linear sequence-`or` implication/followed-by antecedents, finite ranges, finite-window `within`, recursively nested finite `and`/`intersect`, and finite/unbounded repetition of fixed-linear or finite variable-endpoint operands publish independent endpoints. Same-tick duplicate tokens, delayed consequences, disjoint exhaustion, and branch-local payload have exact action counts. The bounded parallel scheduler represents every result as an explicit endpoint token rather than an OR-reduced branch bit. | Static NFA merge vertices still cannot retain general success/pass/cover multiplicity. Unbounded, nested-`within`, and multiclock nonlinear branch graphs need the runtime worklist producer rather than bit-set merges. | `t_cover_sequence`, `t_assert_multicycle_rep`, `t_assert_multicycle_rep_unbounded`, `t_prop_followed_by_sequence`, `t_sequence_and_payload`, `t_sequence_within_range`, `t_sequence_intersect_payload`, `t_property_nfa_counts`, `t_property_sexpr_multi` |
| Temporal property `if`/`case` | Partial | Basic branch selection, vacuity, named bodies, and temporal branches work when only a fail outcome is required. | Negation, cover, and assertions with pass actions are explicitly rejected because branch expansion multiplies outcomes. This depends directly on a general outcome/multiplicity model. | `t_property_if_else`, `t_property_case`, `t_property_nfa_msgs_unsup` |
| `until`, `until_with`, `s_until`, `s_until_with` | Partial | Top-level boolean operands and implication consequents are supported; strong forms track pending attempts at end of simulation. | Nested/complex property expression use and multi-cycle operands are explicitly unsupported. PExpr has defensive assumptions that complex forms were rejected earlier, so incomplete classification can become an internal error. | `t_property_until`, `t_property_until_implication`, `t_property_until_strong_implication`, `t_property_sexpr_unsup` |
| `always` / `s_always` | Partial, broad | Unbounded weak `always` simplification, bounded `always`/`s_always`, liveness, large bounds, custom EOS actions, pending-attempt multiplicity, delayed/ring state, and several compositions have executable tests. Direct exact consecutive repetition, finite ranged sequences, finite sequence-`or`/`and`/`intersect`/`within`, and a single-cycle implication with any of those finite sequence consequences use one independent child attempt per window offset and clone branch-local payload before match items. Sequence-`or` branches may contain bounded repetition and finite ranges; sequence-`and` completes at the later paired endpoint, `intersect` requires a common endpoint, and `within` retains every legal placement. First success is one child outcome, complete exhaustion is one rejection, and strong EOS is delivered once per root attempt. | General nested property/sequence operands remain topology-restricted and inherit the endpoint/payload limits of their operand lowering. | `t_prop_always`, `t_prop_always_range`, `t_prop_always_parallel`, `t_property_bounded_always_consequent`, `t_prop_s_always_liveness`, `t_prop_s_always_eos_count`, `t_prop_always_unsup` |
| `nexttime` / `s_nexttime` | In progress, broad | Current uncommitted work implements count validation, static NFA alignment, weak/strong EOS distinction, nesting, and custom failure action for strong pending attempts. | Must be revalidated after the current diff settles. It still inherits NFA multiplicity/payload limits, and counts above 32 bits are implementation-limited. | `t_property_nexttime`, `t_property_nexttime_eos`, `t_property_nexttime_bad`, `t_property_nexttime_limit_bad`, `t_property_nexttime_unsup` |
| `eventually` / `s_eventually` | In progress | Current uncommitted work implements bounded ranges, finite-window weak/strong EOS behavior, unbounded process-keyed attempts, and selected fixed linear delayed sequences. Finite ranges are also being integrated into the NFA for composition. | Nonlinear/ranged nested sequences still fall into an explicit unsupported path in PExpr. The NFA/PExpr ownership boundary is moving and must be tested for every composition. The linear-sequence rewrite depends on sampled `$past` state and does not replace general payload. Several old unsupported goldens are stale. | `t_property_eventually_range`, `t_property_s_eventually*`, `t_property_pexpr_unsup`, `t_property_unsup`, `t_assert_always_unsup` |
| General `strong(sequence)` / `weak(sequence)` | Partial, broad | `weak(sequence)` has EOS tests. Operator-specific strong forms (`s_always`, `s_until`, `s_nexttime`, `s_eventually`) have dedicated implementations. Process-backed explicit-strong properties use the assertion-process registry for exact per-instance EOS multiplicity; overlapping pending OR attempts each execute the user action, while selective `$assertkill` and asynchronous `disable iff` remove killed attempts. | Property shapes still rejected by their underlying nonlinear, ranged-payload, or multiclock lowering remain unsupported; strength does not make those operands compositional. | `t_prop_weak`, `t_prop_strong_unsup`, `t_prop_strong_default_unsup`, `t_sva_ieee_b_strong_unsup`, `t_assert_ctl_pexpr_kill`, `t_property_disable_async` |
| Abort operators | Partial, broad | `accept_on`, `reject_on`, synchronous variants, nested aborts, disable interaction, and in-flight NFA clearing are implemented for supported bodies. | Body shapes rejected by other operators remain unsupported. Abort of payload-bearing attempts and same-tick region ordering need differential tests once the dynamic attempt engine exists. | `t_property_accept_reject_on`, `t_property_abort_implication`, `t_property_disable_iff_*` |
| `expect` | Partial | One fixed-linear or finite-ranged attempt starts on the next property clock, blocks the caller, resumes after Observed, executes pass/fail/vacuous actions, and captures automatic task arguments independently. | General nonlinear property expressions remain explicitly unsupported. | `t_expect`, `t_sva_ieee_b_expect_unsup` |
| Checker assertions | Partial | Unit-level checker declarations/instances, ports, ordinary procedural content, and basic contained concurrent assertions work in `t_checker`. | Checker declarations below unit level, recursive checker instances, `rand`, port defaults, and procedural checker instantiation are unsupported. Existing `t_checker_unsup.v` contains several TODO-only forms, so passing `t_checker` is not checker-complete. | `t_checker`, `t_checker_top`, `t_checker_unsup` |

## Stage 3 audit: clocks, values, methods, control, and APIs

| Area | Status | Current supported subset | Gap or failure risk | Reusable regressions |
|---|---|---|---|---|
| Basic assertion clock inference | Supported for common cases | Explicit property clock, default clocking, a clocked procedural context, global clocking sampled functions, and a leading clock on a named sequence are handled. Missing clocks are diagnosed. | This does not imply nested clock-flow support. | `t_assert_unclocked_bad`, `t_property_default_clocking_sexpr`, `t_assert_procedural_gated`, `t_assert_seq_clocking` |
| Nested/multi-clock sequence/property | Partial | Linear `##0`/`##1`, overlapped/nonoverlapped implication, destination-clock sampled history, local payload, disable cancellation, finite and unbounded ranged antecedents, unbounded first-success consequents, cover-sequence `or` handoffs, and value-change clocking events have executable tests. | Nonlinear composition, multiple semantic leading clocks, and payload-bearing variable endpoint graphs remain open. | `t_sva_ieee_b_multiclock`, `t_sva_multiclock_*`, `t_assert_seq_clocking_changed` |
| `$past` | Partial, broad | Default/inferred clock, constant positive tick count, aggregate sampling, gated history, explicit fourth-argument clocks, global-clock helper, and destination-clock history are implemented. With `--fourstate`, direct `$isunknown($past(...))` distinguishes insufficient gated history and evaluates the IEEE 16.5.1 default sampled value for uninitialized/initialized four-state variables, two-state variables, and nets. Valid history preserves dynamically assigned X and Z for directly assigned packed module variables. | Full nonlinear nested clock flow and broader four-state storage/expression shapes are absent. | `t_assert_past`, `t_past`, `t_past_funcs`, `t_sva_past_default`, `t_sva_sampled_fourstate`, `t_sva_ieee_a_core`, `t_sva_multiclock_timeprecision`, `t_property_nfa_past_sched` |
| `$sampled` | Partial | Expression sampling, action-block sampling, fixed-delay sequence disable, and process-backed `s_eventually` disable cancellation have executable regressions. | Direct use in a sensitivity list and writes inside sampled expressions remain unsupported. Four-state values are not preserved in the default model. | `t_assert_sampled`, `t_sampled_expr`, `t_sampled_expr_unsup`, `t_sampled_sensitivity`, `t_property_sexpr_disable_sampled`, `t_property_disable_iff_unsup` |
| `$rose`, `$fell`, `$stable`, `$changed` | Partial, broad | Inferred/default clock, standard explicit `clocking_event`, legacy bare-expression clock, global clock forms, vector-LSB edge rules, and aggregate stability have tests. Explicit-clock behavior distinguishes the current context sample from the strictly prior explicit-clock sample; an empty trailing clock argument infers the context clock. The AssertPre formulas use case equality/inequality, and an executable `--fourstate` oracle checks exact dynamic X and Z transition counts. | Differential coverage remains thin for reset/disable region interactions, same-time multiple events, compound expressions, and non-module storage. | `t_sva_sampled_explicit_clock`, `t_sva_sampled_fourstate`, `t_past_funcs`, `t_assert_stable_unpacked`, `t_assert_preponed_nba`, `t_assert_pre` |
| Four-state SVA truth and sampling | Partial, broad | Constant folding handles four-state literals. Under `--fourstate`, hidden unknown/Z masks are allocated before tristate lowering and accompany the supported storage and expression subset through sampled history. Executable tests cover dynamic X/Z Boolean truth, logical/case equality, asymmetric `inside`/`case inside` wildcard matching, `$isunknown`, implication antecedent vacuity and consequent failure, cover, `disable iff`, valid `$past`, sampled edge/stability functions, exact X/Z change/edge sensitivity in both `always` and procedural event controls, packed net-output/inout transport, and same-strength tri/interface/modport resolution. | Nested dynamic/queue/associative storage, complex tristate expressions, unsupported operators, `case matches` patterns, top-level non-VPI X/Z injection, and DPI do not yet have a complete four-state contract. | `t_sva_fourstate_dynamic`, `t_sva_fourstate_case`, `t_sva_fourstate_ports`, `t_sva_fourstate_return_unsup`, `t_sva_sampled_fourstate`, `t_sva_ieee_a_fourstate_unsup`, `t_sva_past_default` |
| Sequence methods `.triggered`, `.matched`, `.ended` | Partial | `.triggered` has endpoint-time-slot lifetime and empty-match tests. `.matched` carries a source endpoint to the first subsequent destination clock, including the simultaneous-clock boundary. Named-sequence event controls support fixed/ranged delay, `or`, and exact/ranged goto. Automatic typed actuals use independent per-invocation monitors for direct/compound waits, including mixed `.triggered || .matched` event sets. | Full nonlinear/multiclock sequence composition and function-context activation remain open. `.ended` is legacy rather than an IEEE 1800-2023 endpoint method. | `t_sva_ieee_b_clock_methods`, `t_sva_ieee_b_clock_matched`, `t_sva_ieee_b_clock_methods_unsup`, `t_assert_seq_event`, `t_sequence_endpoint_auto` |
| Assertion control | Partial, broad | Runtime state supports lock/unlock, on/off, kill generations, pass/fail/vacuous/nonvacuous controls, assertion/directive masks, exact lists, hierarchical levels 0/1/2, generated scopes, child-origin controls, and per-instance explicit plus UNIQUE/UNIQUE0/PRIORITY state. NFA, deferred, and PExpr paths share the state; every PExpr fork branch registers its assertion state, so selective KILL terminates matching live children even after the producer exits. Handle-selective Assertion VPI uses the same state and callbacks. | Non-constant directive type expressions retain a clean diagnostic. | `t_assert_ctl_arg`, `t_assert_ctl_concurrent`, `t_assert_ctl_lock*`, `t_assert_ctl_pass_actions`, `t_assert_ctl_selective`, `t_assert_ctl_hierarchical*`, `t_assert_ctl_unique_hierarchical*`, `t_assert_ctl_pexpr_kill`, `t_sva_assertion_vpi` |
| Assertion VPI objects and callbacks | Partial | Static assertion handles retain directive kind, source name/full name, file/line/column, and an actual user-hierarchy `VerilatedScope` even when the containing module is inlined. They are registered by the symbol-table constructor and are discoverable before the first model evaluation. `vpi_iterate(vpiAssertion, NULL)`, direct-instance iteration, `vpiScope`, and `vpi_handle_by_name` are executable for concurrent assert/assume/cover/restrict and immediate assert/assume/cover. Handle-selective `vpi_control`, per-assertion 64-bit coverage metrics/reset, and all eleven control callback reasons use the shared runtime state. Callback time, assertion handle, user data, remove/release lifetime, and reentrant lock-safe dispatch are checked in inline and split no-inline builds. | Property/sequence handles, assertion reset semantics, and attempt/success/failure/vacuous/disabled-evaluation callbacks with exact attempt start time remain open. Aggregate counters cannot substitute for attempt identity. | `t_sva_assertion_vpi`, `t_sva_assertion_vpi_noinl`, `t_sva_ieee_b_vpi_smoke` |

## Immediate correctness and regression hazards

1. **Payload loss is the architectural critical path.** Do not extend more
   composite syntax by cloning boolean NFA paths until an attempt can carry a
   local value and an endpoint identity.
2. **Assertion VPI control still needs stable external identities.** The
   elaborated assertion-instance index resolves relative/absolute hierarchy
   names, generated scopes, exact assertion identifiers, recursive runtime
   levels, and implicit unique/unique0/priority checks in both inlined and
   `--fno-inline` models. The internal state is not yet exposed as Assertion VPI
   objects or callback/control handles.
3. **Strong EOS behavior is fragmented.** `s_until`, `s_eventually`,
   `s_nexttime`, and bounded `s_always` use different finalization mechanisms.
   They must share action control, kill/disable handling, sampled action values,
   and per-attempt multiplicity.
4. **NFA-to-PExpr fallback is an internal-error boundary.** `V3AssertPre`
   contains assertions/comments saying complex PExpr forms should already have
   been rejected or claimed by `V3AssertNfa`. Every new operator/composition
   needs a classification test that proves unsupported shapes produce a clean
   diagnostic instead of a nested `AstPExpr` or stale multi-cycle node.
5. **Current eventually work has stale regression expectations.** At least
   `t_property_pexpr_parse_unsup.out`, `t_property_unsup.out`,
   `t_assert_always_unsup.out`, and the unused
   `t_property_s_eventually_unsup.out` still mention bounded eventually as
   unsupported. Each driver/source must be split into supported semantic cases
   and genuinely unsupported cases, then goldens regenerated by the harness.
6. **Parser coverage is not semantic coverage.** Checker constructs, generic
   method calls, assertion-control selector arguments, and VPI constants all
   demonstrate forms that can parse or compile without implementing their IEEE
   behavior.

## Recommended dependency order

1. **Stabilize the current `nexttime`/`eventually` diff.** Finish targeted
   semantics, remove stale unsupported expectations, and run the complete
   assertion/property/sequence subset before building on it.
2. **Introduce a common attempt representation.** Minimum fields are attempt
   identity/start age, current state, branch/endpoint identity, status, and a
   typed payload area for locals/match items. Keep the existing bit/ring fast
   path when analysis proves the property payload-free and multiplicity-free.
3. **Unify outcome delivery.** A common pass/fail/vacuous/disabled/killed/EOS
   interface should drive action blocks, cover counts, and future VPI callbacks.
   Complete simultaneous endpoint multiplicity and all strong/weak finalization
   here.
4. **Complete local variables and repetition.** Use the attempt payload for
   ranged/composite locals, zero repetition, `[=M:N]`, repeated multi-cycle
   operands, and first-match side effects.
5. **Complete composition.** Remove topology restrictions from `and`, `or`,
   `intersect`, `within`, temporal `if/case`, nested until/followed-by, and cover
   sequence only after identity/multiplicity is preserved.
6. **Implement `expect` and complete checker integration.** Both can reuse the
   attempt/outcome engine; `expect` additionally needs a blocking procedural
   wait and EXPECT-specific assertion control.
7. **Decide and implement the four-state contract.** Either make SVA depend on
   the experimental four-state value path or explicitly scope conformance to
   two-state mode. Then differentially test all sampled functions and vacuity.
8. **Finish Assertion VPI.** Hierarchical assertion lists, recursive runtime
   levels, and selective UNIQUE/UNIQUE0/PRIORITY masks work. Add stable objects,
   counters, callbacks, and the common outcome interface to VPI.
9. **Generalize nonlinear clock flow last.** Preserve the existing linear
   cross-clock paths as mandatory regressions, but defer arbitrary clock flow
   through nonlinear operands and uncommon sequence-method activation contexts
   until the more frequently used single-clock/value/API work is complete.

## Existing regression groups to reuse as gates

Run these groups in this order during implementation; expected-unsupported
tests are as important as positive tests because they guard internal-error
boundaries.

1. `t_property_nexttime*`, `t_property_eventually_range`,
   `t_property_s_eventually*`, `t_prop_s_always*`, `t_property_until*`,
   `t_prop_weak`, `t_prop_strong*`.
2. `t_property_local_var*`, `t_sequence_local_var`, `t_property_sexpr_multi`,
   `t_property_nfa_counts`.
3. `t_assert_consec_rep*`, `t_assert_goto_rep`, `t_assert_nonconsec_rep`,
   `t_assert_rep_*`.
4. `t_sequence_bool_ops`, `t_sequence_intersect*`, `t_sequence_within*`,
   `t_sequence_first_match`, `t_sequence_sexpr_throughout`,
   `t_property_nfa_composites`, `t_property_nfa_msgs_unsup`.
5. `t_property_if_else`, `t_property_case`, `t_prop_followed_by*`,
   `t_property_accept_reject_on`, `t_property_disable_iff*`.
6. `t_assert_seq_clocking*`, `t_assert_clock_event_unsup`,
   `t_property_clock_collision_unsup`, `t_past_funcs`, `t_past_unsup`,
   `t_sampled_expr*`.
7. `t_assert_ctl*`, `t_checker*`, `t_expect`, `t_cover_sequence*`,
   `t_cover_property`.

After these targeted gates pass, run all assertion/property/sequence tests,
then the full regression and the external-project assertion/cover suites.

## Stage 2 design review: dynamic attempts and per-attempt payloads

This section is a design proposal based on the current AST and pass ordering. It
does not describe an already-complete implementation. The recommended shape is a
hybrid: retain `V3AssertNfa` as the fast path for properties proved not to need
attempt identity, payload, or endpoint multiplicity, and lower all other shapes
to `AstPExpr` coroutines.

### Why `AstPExpr` is the right execution primitive

`AstPExpr` already has the lifetime and scheduling machinery Stage 2 needs:

- `V3AssertPre` emits `AstPExpr` bodies containing automatic `BLOCKTEMP`s,
  loops, event controls, and `AstPExprClause` outcome sites for eventually and
  repetition operators.
- `V3Assert::assertBody` turns an `AstPExpr` into an asynchronous
  `AstFork(JOIN_NONE)`. `V3Assert::visit(AstPExprClause)` replaces every clause
  occurrence with a clone of the corresponding action block, so distinct
  endpoint occurrences need not first be collapsed to one Boolean.
- `V3Fork::makeDynamicScopes` preserves automatic variables which escape over a
  timing control, and `V3Fork::makeTasks` turns asynchronous fork branches into
  coroutine-capable tasks. These passes run after `V3AssertNfa`, `V3AssertPre`,
  and `V3Assert` in `Verilator.cpp`.

Consequently, Stage 2 should generate ordinary procedural AST under
`AstPExpr::bodyp()` and let the existing timing/fork pipeline lower it. A second
runtime scheduler, an SVA-specific C++ interpreter, or module-global state per
property would duplicate existing mechanisms and should not be the first patch.

There is one important boundary: `V3Fork` preserves lifetime, but it does not
know SVA payload-copy semantics. A writable automatic variable referenced from
multiple asynchronous child branches can deliberately become shared dynamic
scope. That is correct for attempt-control state, but incorrect for payload that
must fork into independent branch values. The SVA compiler must make those
copies explicit before `V3Fork` runs.

### Required semantic invariants

The dynamic path should maintain these invariants explicitly:

1. Every sampling-clock activation creates a root attempt. A false implication
   antecedent may resolve that attempt vacuously; a true antecedent continues
   with an independent payload.
2. Every property-local variable and every sequence match-item value belongs to
   one root attempt. Overlapping attempts never share it.
3. A sequence branch receives a value snapshot of its parent's payload. Writes
   in one branch do not modify its siblings.
4. A sequence match is an endpoint event, not only a Boolean. Its token carries
   at least root-attempt identity, start tick, end tick, deterministic path
   ordinal, and the endpoint payload snapshot.
5. Operators preserve all endpoint events required by their semantics. A merge
   must not silently deduplicate two matches merely because they occur on the
   same tick.
6. State intentionally shared between branches -- cancellation, winner, join
   bookkeeping, and finalization -- is separate from branch payload and has a
   clearly identified owner.
7. Every terminal path performs exactly one required cleanup of live-attempt
   registration, including disable and end-of-simulation paths.

### Preserve property locals until an attempt exists

The current named-property inliners lose the needed ownership boundary.
`V3AssertNfa::inlineNamedProperty` promotes every non-port local to a static
`MODULETEMP`; `V3AssertPre::substitutePropertyCall` does the same except for the
special-cased finite ranged shape selected by `isSimplePayloadRangeSpec`. The
NFA path then uses `liftMatchItemSubstitutions` to replace a fixed-delay local
read with `$past(rhs, K)`. That is useful as a narrow optimization, but it cannot
represent overlapping attempts with composite/ranged paths and distinct
endpoint payloads.

The smallest AST transport change is to use the currently unused fourth child
of `AstPropSpec`:

```text
AstPropSpec
  op1  senses
  op2  disable
  op3  property expression
  op4  call-site property locals and their initialization statements
```

Concretely, add an `@astgen op4 := localsp : List[AstNode]` child and an optional
constructor argument in `V3AstNodeOther.h`; update `AstPropSpec::dump` and
`dumpJson` handling as generated/manual AST conventions require. During property
inlining:

- Clone each non-IO `AstVar` as a `BLOCKTEMP` with
  `AUTOMATIC_EXPLICIT` lifetime instead of attaching it to the module.
- Clone the corresponding `AstInitialStaticStmt` / `AstInitialAutomaticStmt`
  initialization AST and remap both initializer and body references to the
  call-site clones.
- Append the clones to the resulting `AstPropSpec::localsp()`. Nested property
  calls append their own renamed locals rather than overwriting the outer list.
- Keep formal-port substitution textual as it is today, but perform port and
  local reference remapping in one traversal so an initializer can reference a
  formal or an earlier local.

The dynamic compiler then unlinks `localsp()` into the first block of the root
`AstPExpr`. This gives each invocation of the generated async fork a fresh
automatic instance. A static/NFA fast path may lower locals differently only
after an analysis proves the transformation equivalent; the default
representation must not discard attempt ownership.

An alternative is a new assertion-only payload AST node, but it would require
extra clone, dump, width, and deletion plumbing before providing value. Carrying
the existing declaration and initialization nodes on `AstPropSpec` is the
smaller first patch and leaves their normal semantics visible to later passes.

### Compile match items inside the owning coroutine

For an expression such as `(a, v = data)`, the dynamic path should compile:

```text
if (sampled(a)) {
    v = sampled(data);
    <continue sequence with this attempt's payload>
} else {
    <no sequence endpoint, or vacuous property result in implication context>
}
```

The assignment must not be hoisted to `always_comb`, a clocked NBA assignment,
or a module variable. The sampled RHS is evaluated at the match-item endpoint,
and subsequent references use the automatic `v` in the same coroutine frame.
This also removes the need to synthesize `$past(rhs, K)` on the dynamic path.
The current `$past` rewrite can remain temporarily for a proven fixed, linear,
payload-equivalent NFA shape, but the classifier must run before that rewrite
mutates the tree.

At a branch or ranged-endpoint split, emit fresh automatic declarations in the
child branch and initialize them from the parent's payload before the child can
suspend:

```text
fork
  begin
    automatic T v_branch = v_parent;
    <branch continuation using v_branch>
  end
  ...
join_none
```

All references in that branch are remapped to `v_branch`. This explicit copy is
essential: relying on `V3Fork::makeDynamicScopes` for a writable outer `v_parent`
would make branches share one dynamic-scope member. By contrast, a compiler
generated `cancelled` or `winner` variable may intentionally remain in the
outer attempt frame and be shared by child branches.

### Dynamic sequence compiler interface

Do not extend the current shape-specific block in
`V3AssertPre::visit(AstImplication)` for every operator. Introduce a small
recursive compiler, initially private to `V3AssertPre.cpp` and split into
`V3AssertDyn.{h,cpp}` once more than the first two operators are supported. A
continuation-oriented interface avoids constructing a second persistent AST:

```text
compileSequence(sequence, context, onEndpoint)
compileProperty(property, context, outcomeSink)

context:
  assertion clock and disable expression
  root attempt handle
  current start tick
  payload variable mapping
  path ordinal
  shared control mapping

onEndpoint(payload, startTick, endTick, pathOrdinal):
  procedural AST to execute for every endpoint occurrence
```

The compiler result should be a statement/DAG builder, not a single
`termVertexp`. This is the key difference from the current NFA `BuildResult`,
whose merged terminal and `midSources` cannot carry a different payload for
each path.

For small fixed delays, emit direct event controls. For runtime or large finite
ranges, emit a counter loop; do not clone `n-m+1` complete continuations at
compile time. At every eligible delay, evaluate the suffix and invoke/spawn the
endpoint continuation with a payload snapshot. For an unbounded upper range,
the loop remains live until disable, a surrounding winner/cancel condition, or
end of simulation.

### Ranged concatenation and endpoint multiplicity

For `prefix ##[m:n] suffix`, successful `prefix` completion creates a search
attempt:

1. Advance to the first eligible tick, including the operator's precise `##0`
   behavior.
2. At every tick in the range, start/evaluate `suffix` with a child payload
   copied from the prefix endpoint.
3. Deliver every successful suffix endpoint to the caller. Do not stop at the
   first success unless a surrounding `first_match` or property operator says
   to do so.
4. A failed suffix candidate is not automatically failure of the whole ranged
   sequence while later candidates remain possible.

The existing simple ranged-payload code searches until the first true endpoint
and emits one pass/fail clause. It is a useful coroutine proof, but it is not the
general ranged-sequence implementation because it discards additional matches
and cannot feed a composite suffix.

### Composite operators

The exact endpoint pairing and tie rules must be locked down by
standard-derived differential tests, but the implementation substrate should
support the following without another representation change:

- `or`: run both operands as child searches, with separate payload copies, and
  forward the union of their endpoint tokens. Same-tick endpoints remain
  distinct when observable by a cover/action context.
- `and`: run both operands from the same start. A coordinator consumes endpoint
  tokens from both sides and emits every legal combined endpoint, retaining the
  payload selected by the language's local-variable flow rules. It cannot be a
  pair of global `done` bits because each side may produce multiple endpoints.
- `intersect`: use the same coordinator but pair only endpoints satisfying the
  required common-end condition.
- `within`: tokens need both start and end ticks so the coordinator can test
  interval containment; a single match bit is insufficient.
- `first_match`: place `winner` and, if necessary, winning end tick/path ordinal
  in shared attempt-control storage. Each endpoint competes to publish a
  winner; later endpoints observe cancellation and exit. Equal-tick lexical
  ordering must follow the IEEE rule established by tests rather than host
  coroutine scheduling accident.

For `and`, `intersect`, and `within`, an endpoint coordinator can initially be
generated as automatic queues/records owned by the root `AstPExpr` attempt. If
the supported AST/runtime queue operations make that disproportionately large,
an assertion-internal compiler-generated class with typed endpoint records is a
reasonable second step. Module-static done latches are not, because they erase
root-attempt identity.

### Outcome delivery and end of simulation

The first Stage 2 patches can keep `AstPExprClause`. Because it is a statement,
placing one at the endpoint continuation naturally preserves multiple cover
hits and action executions. `V3Assert::visit(AstPExprClause)` already clones the
right action block at every occurrence.

Property assertions need a root coordinator when multiple sequence endpoints
represent alternative ways to satisfy one obligation. It decides when a root
attempt has passed, failed, passed vacuously, or is still pending; sequence cover
can deliver endpoint clauses immediately. A later cleanup may extend
`AstPExprClause` with an outcome enum and optional attempt/endpoint metadata for
VPI, but that is not prerequisite for correct payload storage.

The current process-keyed active maps used by process expressions must not use
map presence as a proxy for endpoint multiplicity. If one root process owns all
children and publishes one final property outcome, a root-process key is
sufficient. If multiple unresolved obligations are independently observable,
store a count/token collection. Capture the root process identity before nested
forking because `process::self()` in a child names the child process, not the
root attempt.

Finalization should be emitted through one epilogue per root attempt. Normal
completion, `disable iff`, first-match cancellation, killed children, and EOS
must all unregister exactly once. Strong/weak EOS behavior belongs in the root
outcome coordinator; individual search branches should report "pending/no more
endpoint" rather than invoke the assertion action on their own.

### Concrete code ownership

The following symbols are the smallest practical edit surface:

- `src/V3AstNodeOther.h`, `AstPropSpec`: add call-site local/initializer
  storage; `src/V3AstNodes.cpp`, `AstPropSpec::dump`/`dumpJson`: expose it in
  diagnostics as appropriate.
- `src/V3AssertNfa.cpp`, `prepareAssertionProp`: classify and decline the
  dynamic-required property before local promotion or match-item rewriting.
  `inlineNamedProperty` must preserve locals when used by the dynamic route.
  Restrict `liftMatchItemSubstitutions` to the proven static fast path.
- `src/V3AssertPre.cpp`, `substitutePropertyCall`: replace
  `m_dynamicPropLocals` and `isSimplePayloadRangeSpec` shape state with the
  `AstPropSpec`-owned locals. `visit(AstImplication)`, `visit(AstSExpr)`, and the
  existing `createRepPExpr` patterns are the initial integration/reference
  points for the recursive compiler. `visit(AstPExpr)` remains responsible for
  common attempt wrappers such as disable snapshots.
- `src/V3Assert.cpp`, `assertBody` and `visit(AstPExprClause)`: initially reuse
  unchanged. Extend only when unified outcome metadata or root coordination can
  no longer be represented in the generated procedural AST.
- `src/V3Fork.cpp`, `makeDynamicScopes`/`makeTasks`: no initial semantic change
  is expected. Add focused regressions proving branch payload copies remain
  private and shared cancellation state remains shared before changing this
  general-purpose pass.
- `src/Verilator.cpp`: change only if the dynamic compiler is split into a new
  `V3AssertDyn` pass. Place it after any non-mutating eligibility analysis and
  before `V3AssertPre`; do not let `V3AssertNfa` partially rewrite a property
  and then hand the remainder to it.

The eligibility classifier should be conservative and side-effect free. Route
to the dynamic path when any of these are present: a property local, match item,
ranged/unbounded delay feeding a composite continuation, endpoint-multiplying
composition, `first_match`, or a context whose actions/covers observe endpoint
multiplicity. Only route to NFA when analysis proves that one state bit per NFA
state is semantically sufficient.

### Minimal staged patches

1. **Local transport and fixed-delay proof.** Add `AstPropSpec::localsp`, clone
   declarations/initializers per call, and compile a linear implication with
   match items to an `AstPExpr`. Test overlapping root attempts that capture
   different values and inspect those values in both pass and fail actions.
   Keep the static NFA for payload-free properties.
2. **Finite ranged concatenation.** Replace the current first-success special
   case with per-candidate continuation invocation. Cover multiple endpoints on
   one root attempt, a composite suffix, `##0`, lower bound zero, and overlapping
   attempts. Add a range-size test to prevent AST/code-size growth proportional
   to the numeric upper bound.
3. **`or` and `first_match`.** Add explicit branch payload cloning, union
   endpoints for `or`, then shared winner/cancellation state for `first_match`.
   Test same-tick endpoints and match-item side effects.
4. **Endpoint coordinator.** Introduce start/end-bearing endpoint records and
   implement `and`, `intersect`, then `within`. Test operands that each yield
   more than one endpoint; this is the case that exposes a Boolean done-latch
   implementation as incorrect.
5. **Repetition and unbounded search.** Reuse the continuation compiler for
   ranged `[*]`, `[->]`, and `[=]`, including zero counts and multi-cycle
   operands. Add disable/kill/EOS cleanup and strong/weak outcome tests.
6. **Outcome/VPI consolidation.** Only after functional semantics stabilize,
   add structured outcome metadata and share it with assertion control, cover
   accounting, and VPI callbacks.

Each phase should keep a static-versus-dynamic differential test for an
equivalent payload-free property, plus a generated-code/performance gate. The
external OpenTitan `tlul_assert` set is a useful early project gate for local
sequence variables and match items; AXI Matrix assertions add broader composite
coverage. The full UVM project suites remain final integration gates because
their runtime is not a practical inner loop for this compiler work.

### Principal risks and mitigations

- **Accidental shared payload:** explicit child-local clones and var-ref remaps;
  never infer SVA value semantics from `V3Fork` capture behavior.
- **Lost or duplicated outcomes:** endpoint tokens and a single root outcome
  sink; tests count action executions, not just final pass/fail.
- **Host scheduling determines ties:** carry tick/path ordinal and resolve in a
  generated coordinator.
- **Compile-time/code-size explosion:** counters and continuation loops for
  ranges; avoid cloning the whole suffix for every numeric delay.
- **Mixed partial lowering:** the classifier must claim the whole property
  before either NFA local promotion or `$past` substitution.
- **Static-path performance regression:** retain NFA for proven payload-free,
  multiplicity-insensitive shapes and record separate compile/simulation
  budgets for both paths.
- **Cleanup leaks at disable/EOS:** central root epilogue and live-attempt-count
  tests, including repeated disable while child searches are pending.

This design deliberately treats the existing finite ranged-payload lowering as
a feasibility prototype, not as the abstraction to extend. Its successful use
of automatic locals, delays, loops, and `AstPExprClause` demonstrates that the
backend can execute the required coroutine; Stage 2 must generalize the
front-end lowering so attempt identity and endpoint payload are never erased.

## 2026-09-01 multiclock revalidation

The historical multiclock row above no longer describes the current linear
subset. The compiler now parses nested clocking events after `##0`, `##1`,
`|->`, and `|=>`, and lowers the whole linear property through a dynamic
per-attempt process. Strict handoffs reject destination ticks in the source
time step; possibly-overlapping handoffs accept them. The destination clock
continues through a fixed-delay linear suffix. Attempt-local payload and
match-item side effects survive the handoff, and a changed disable epoch gates
the complete post-handoff continuation.

The executable gate is `t_sva_ieee_b_multiclock`: exact action times are 5 for
`##0`/`|->`, 9 for `##1`/`|=>`, two overlapping local-payload attempts
produce two calls with sum 3, a canceled attempt does not later match, and a
destination-clock tail ends at time 23. A named sequence with an explicit
leading clock captures both its `local input` actual and a declaration
initializer on that semantic leading clock, not on the enclosing property's
clock. The declaration-plus-leading-clock grammar is covered directly so a
parser regression cannot hide the clock-flow check. An implicit `$past` in a
destination-clock suffix reads destination-clock history; the regression
deliberately makes source- and destination-clock histories disagree.

Strict handoff timestamps use the scheduler's global timeprecision tick, not
language-level `$time`. `t_sva_multiclock_timeprecision` checks a module with
`timeunit 1ns` and `timeprecision 1ps`, where a simultaneous edge at 1.1 ns
must be rejected but the next destination edge at 1.2 ns must be accepted.

A finite ranged ordinary consequent searches destination-clock ticks from the
lower through upper bound and completes on the first success; an unbounded
ordinary consequent uses the same first-success policy without a final failed
endpoint. A finite ranged antecedent instead publishes every successful
endpoint and starts an independent consequent for each. Payload-free unbounded
ranged antecedents use the same producer indefinitely; each `|->` or `|=>`
endpoint forks an independent consequent, while the producer remains active.

`t_sva_multiclock_range_antecedent` checks that two successful source endpoints
produce two destination actions, while `t_sva_multiclock_unbounded` checks two
overlapping unbounded searches and disable cancellation. A root cover-sequence
`or` now runs both fixed-linear branches and preserves distinct endpoints on
different destination clocks; `t_sva_multiclock_or` observes two actions and
their exact time sum. This exposed and fixed a general `V3Assert` bug where its
assertion-on guard hoisting could replace an `AstFork`'s required `AstBegin`
branch with an `AstIf`, causing a later internal error.

Ranges containing match items or a nested clocking event, general nonlinear
multiclock compositions, and multiple semantic leading clocks remain cleanly
unsupported pending the common endpoint-producer/token representation. The
latest standard matrix run is 39 PASS, 0 FAIL; the new multiclock OR and range
tests plus the directly affected OR/local/history tests also pass.

## 2026-09-01 process-backed assertion kill

Global `$assertkill` previously advanced the NFA/observed-deferred generation
but did not terminate an already-running `AstPExpr` coroutine. This affected
property-local, ranged, until, and multiclock attempts: OFF prevented new root
starts, yet a suspended old attempt could still resume and execute an action.

Each controlled directive now owns a `VlAssertionState`. Process-backed
concurrent attempts register their `VlProcess` against that exact state. Global
KILL selects states by assertion/directive type; level-0 assertion-list KILL
selects exact states. Both snapshot matching live processes under the registry
mutex, then release the mutex before disabling them. An RAII guard unregisters
on normal completion and coroutine destruction. A launch-generation capture
also rejects a branch killed after its parent created the fork but before its
synthetic start sentinel registered the process. OFF does not traverse or kill
the registry.

`t_assert_ctl_pexpr_kill` selects the dynamic property-local/ranged path. It
first tests global KILL, then selectively kills one pending assertion while its
peer remains live and fails exactly once. `t_assert_ctl_selective` also proves
exact list isolation, multiple targets, and global control after selective
control. The implementation honors an explicitly requested process
in the timing dependency graph, keeps declaration nodes outside the generation
gate, and puts the registry-kill dependency under `VM_TIMING`; the existing
`t_assert_ctl_immediate` no-timing link remains unchanged. Eleven focused
control, PExpr, local-payload, and multiclock drivers pass.

## 2026-09-01 sequence endpoint-method boundary

The static endpoint-event implementation now enforces two standard restrictions
before synthesizing a monitor. A sequence instance with an `input` or `inout`
local-variable formal cannot use `.triggered` or `.matched` (IEEE 1800-2023
16.8.2), and `.matched` is illegal inside sampled-value functions (16.13.6).
Both error paths replace or detach the original method expression so later
passes receive a well-formed AST. `t_assert_seq_method_bad` covers the local
formal case plus `$sampled` and `$past`; the existing positive `.triggered` and
cross-clock `.matched` tests remain green.

This does not make every automatic reference illegal. An ordinary typed
sequence formal may receive an automatic task value, but the synthesized
module-static cover/event cannot safely retain that activation. Supporting the
legal case needs a dynamic monitor whose argument snapshot, endpoint state, and
lifetime belong to each task invocation. Sharing one module event or one
MODULETEMP actual would alias reentrant calls, so the current compiler keeps
that narrower case as a clean Unsupported boundary.

## 2026-09-01 temporal property-control checkpoint

The historical Stage 2 gap for property `if` and `case` is now partially
closed. Static NFA lowering remains suitable for fail-only use, where vacuous
branches cannot execute a user pass action. Assertions with pass actions and
cover directives instead route linear property-control trees through a
process-backed selected-branch continuation. This preserves branch identity,
different completion times, and multiple attempts that complete in the same
tick without multiplying unselected or vacuous outcomes.

`t_property_control_actions` checks true and false `if` selections, a selected
failure, two explicit case items ending together, a no-match/no-default
vacuous attempt, and a delayed default. Pass, failure, and cover actions are
all checked by exact counts. The focused generated model is 0.141 MB, avoiding
the static graph expansion observed when outcome-bearing branches were naively
merged.

Negation is handled on the same process-backed path: original failure becomes
a nonvacuous success, while both vacuous and nonvacuous success become failure.
For a negated cover, original failure clauses are retained until after this
complement, rather than being discarded by ordinary cover lowering. Nonlinear
property-control branches remain deliberately Unsupported pending the general
endpoint representation.

## 2026-09-01 implication action-outcome checkpoint

The old single-cycle Boolean implication path preserved truth but discarded the
reason for a true result. Consequently, an assertion such as `a |-> a`
executed its pass action as nonvacuous on every false-antecedent tick, and
`$assertvacuousoff` could not suppress those calls. Direct and named properties
had the same defect.

Assertions with a pass action and a top-level single-cycle implication now use
the static NFA's split vacuous/nonvacuous handlers. `t_assert_vacuous_named`
checks direct and default-formal named properties with both spellings of
`$assertvacuousoff`; `t_property_var_unsup` additionally requires exact
default/explicit formal pass and cover counts.

The ownership rule deliberately excludes bounded `eventually` assertions with
pass actions. Their weak end-of-simulation success and overlapping completion
multiplicity require the existing per-attempt process finalizer. A trial static
route exposed the distinction in `t_property_eventually_range` and
`t_sva_ieee_b_temporal`; both tests again retain exact finite-window and EOS
markers. The focused regression result is 254 PASS, 0 FAIL after rerunning the
two affected temporal tests against the corrected route.

## 2026-09-01 procedural activation and automatic endpoint checkpoint

Procedural concurrent assertions now distinguish two ownership modes before
NFA lowering. An inferred clock executes in the enclosing procedure and may
retain the static fast path. An explicit or default independent property clock
registers one detached attempt at each statement execution; its automatic
operands are captured by the fork frame, and its temporal state is never
shared with a module-wide NFA. `t_assert_procedural_clk_bad` was upgraded from
an Unsupported golden to executable checks for posedge, negedge, and delayed
`|-> ##1` outcomes. The delayed check is essential: the former mixed lowering
started the inner NFA before registration and failed one clock early.

For `.triggered`, an automatic task actual now selects a per-invocation monitor
with a dynamic event and independent continuous sequence attempts. The direct
wait form is lowered to an event control on that frame member, and three
parallel callers produce exactly two enabled hits with payload sum three.
Function-context dynamic endpoint monitors and expressions containing multiple
dynamic endpoint instances still require the general endpoint/outcome
representation. A later checkpoint adds per-invocation automatic `.matched`.

## 2026-09-01 sampled disable for event-wait attempts

`$sampled(...)` in a process-backed `disable iff` no longer has to appear in a
sensitivity tree. A proxy evaluated on the assertion clock drives the existing
disable-generation counter. Unbounded eventually attempts compare their launch
generation after each raw event wait, terminate the search without an outcome
when canceled, and still execute the unconditional active-set cleanup used by
the EOS finalizer. This avoids both a false later pass and a stale strong-EOS
failure.

`t_property_disable_iff_unsup` is now an executable positive regression: one
attempt is canceled at its sampled disable tick and a later attempt completes
with exact pass/fail counts of 1/0. A first implementation exposed that an
automatic cancel declaration had been inserted after a statement; three
eventually directives in `t_property_s_eventually` caught the resulting stale
VarScope. Keeping declarations before initialization fixes the general
coroutine lifetime issue. The final focused result is 263 PASS, 0 FAIL.

## 2026-09-01 value-change clocking-event checkpoint

The assertion front ends no longer impose an edge-only restriction on a
clocking event. A plain `@(clk)` is a legal value-change event and now retains
its `ET_CHANGED` sensitivity through both static NFA and process-backed
lowering. `t_assert_seq_clocking_changed` checks a direct cover property, a
named sequence cover, and a sequence event control against exactly six driven
changes. The adjacent invalid-clock and sequence-reference diagnostics, plus
the developer `--debug-emitv` regression, pass after the change.

## 2026-09-01 fixed-linear conjunction checkpoint

Fixed-linear sequence `and` now has one lowering contract for ordinary and
property-local assertions. The compiler flattens both operands into Boolean
checks keyed by assertion-clock offset and lowers the combined schedule through
the per-attempt continuation path. Different endpoint lengths are preserved:
a shorter successful operand remains satisfied while the longer operand runs,
but a false check rejects at that exact sampling tick.

This route fixes a static NFA done-latch defect where a single-cycle rejecting
operand could disappear instead of producing failure. A trial nested
`join_any` implementation was discarded after overlapping attempts exposed a
null dynamic-frame handle; no shared static variable workaround was retained.
`t_property_local_var_and` checks overlapping captured values and exact
same-cycle/one-cycle failure times both with and without payload. Together with
the NFA composite, sequence Boolean, IEEE A/B, and OpenTitan payload tests, the
focused result is 45 PASS, 0 FAIL. Ranged/repeated operands and branch-local
match-item writes still require the general endpoint/payload merge model.

## 2026-09-01 automatic compound endpoint-wait checkpoint

An automatic task can now use `wait (seq(actual).triggered && guard)` without
placing a dynamic-frame event inside a module-global value-change trigger. The
task registers its per-invocation endpoint monitor, waits directly on that
event, and re-evaluates the original compound condition while the event remains
triggered in the current time slot. If the guard is false, the loop waits for
the next endpoint instead of completing or registering another monitor.

`t_sequence_endpoint_auto` runs enabled and disabled direct waits alongside
compound waits. The first endpoint occurs with the guard false; the second
produces exactly one enabled compound hit with the correct automatic payload.
The four adjacent endpoint-method positive/negative drivers pass.
Function-context monitors and compound expressions containing multiple dynamic
endpoint instances remain open. A later checkpoint adds per-invocation
automatic `.matched`.

## 2026-09-01 unbounded consequent repetition checkpoint

A payload-bearing finite-endpoint sequence repeated with `[*m:$]` is now
supported when it is the consequent of an ordinary implication. This consumer
completes on the first successful endpoint: reaching repetition `m` already
completes the property, so later repetition endpoints cannot change its result.
The implementation reuses the exact-minimum Cartesian endpoint expansion and
its branch-private automatic frames, subject to `--assert-unroll-limit`.

`t_property_local_var_nested_range` now runs the repeated local/match-item case
as `[*2:$]`; two overlapping starts produce exactly two passes, zero failures,
and completion-cycle sum 15. The negative ledger now places the same shape in
an implication antecedent, where every repetition endpoint must start a new
consequent and the first-success reduction would be invalid. That all-endpoints
form remains a clean Unsupported diagnostic pending the general runtime
endpoint producer. Cover-sequence endpoint streams have the same remaining
requirement.

## 2026-09-01 Assertion VPI statistics checkpoint

Each Assertion VPI object now owns atomic attempt, success, failure, vacuous
success, disabled-evaluation, and kill counters. `vpiAssertCoverage` and the six
assertion metric handles expose `vpiCovered`, `vpiCoveredMax`, and both 32-bit
and 64-bit `vpiCoveredCount`; `vpiCoverageReset` clears one assertion. Generated
event calls are emitted only with `--vpi`, so ordinary assertion simulation and
assert-on condition hoisting keep their prior hot path.

The focused VPI regression checks immediate success, direct concurrent success
and failure, `disable iff`, handle types, 32/64-bit count agreement, and reset.
It also exposed and fixed a detached-AST ownership defect in the static NFA's
strong-EOS fail-action clone: the clone is now attached to a temporary owner
while sampled-value lowering walks and possibly replaces it. VPI, PExpr kill,
action-control, deferred, overlap, and assertion-optimization regressions pass.
Vacuous classification for every static-NFA shape, exact overlapping outcome
multiplicity, callback registration/delivery, and per-attempt callback payload
remain open.

## 2026-09-01 cover-sequence endpoint-stream checkpoint

The earlier blanket statement that cover-sequence endpoint streams still need
the future general endpoint producer is now narrower. Three important
single-clock classes execute with multiplicity-preserving process semantics:

- a wide bounded Boolean delay range uses one automatic counter loop per root
  attempt and emits an action at every true candidate endpoint;
- nested finite ranges expand, subject to `--assert-unroll-limit`, into exact
  Cartesian paths whose compiler-generated immediate-start `fork...join`
  branches are taskified before scoping, retaining branch-local cycle-delay
  state across overlapping attempts; and
- exact, finite-ranged, and unbounded goto cover repetition uses a per-attempt
  occurrence counter and emits every endpoint from its minimum count onward.

`t_cover_sequence` compares the 300-cycle range with both an independent
sampled-history oracle and two smaller static ranges. It also compares a two by
two nested range with all four exact paths and compares the goto forms with
procedural reference counters. The first wide-range implementation accidentally
routed through Cartesian expansion, which made timing-generated delay counters
shared fields and produced 805 instead of 1382 matches. Routing the one-level
range to its loop first, disabling loop unrolling, and preserving automatic
branch frames fixed the root lifetime issue; the generated counter is now a C++
coroutine local. A 40 by 40 nested expansion is a stable negative boundary with
a dedicated endpoint-expansion diagnostic.

The remaining endpoint-producer work still includes ranged/repeated forms with
match-item payload at the split, nonlinear `and`/`intersect`/`within` endpoint
coordination, unbounded consecutive cover streams, and the general branch token
needed by multiclock composition. Bare nonconsecutive cover streams are covered
by the following checkpoint.

## 2026-09-01 nonconsecutive cover and automatic matched checkpoint

Bare cover sequences now preserve all endpoint multiplicity for
exact/ranged/unbounded nonconsecutive repetition. One automatic occurrence
counter is allocated per assertion-clock start; it publishes the accepted
occurrence endpoint and every following nonoccurrence endpoint while the count
is in range. Independent per-start procedural counters validate the result.

Automatic task calls to `.matched` now create per-invocation source event,
pending state, destination event, and lifetime state in the dynamic task frame.
Three parallel calls prove that a disabled actual cannot inherit an enabled
caller's state. The destination clock is deliberately the same posedge as the
source sequence: endpoints complete at time 5 and are consumed at time 7, with
two enabled calls producing exact time sum 14. Generated C++ contains separate
dynamic-scope instances for all three calls. The automatic endpoint test and
eight adjacent static, diagnostic, event-control, OpenTitan payload, and cover
endpoint drivers pass.

## 2026-09-01 unbounded antecedent endpoint checkpoint

Payload-free `##[m:$]` antecedents now publish every endpoint and fork one
independent consequent per endpoint for both `|->` and `|=>`. The nonoverlapped
continuation no longer blocks the producer while it waits its extra clock. One
start produces a passing and failing endpoint with exact pass/fail/cover counts
of 1/1/1. Direct `[->m:$]` antecedents use the same process ownership: the first
occurrence is sampled no earlier than the clock after the attempt starts, every
later accepted occurrence publishes another endpoint, and a delayed `|=>`
consequent runs independently. A per-start occurrence oracle distinguishes the
new 1/3 pass/fail counts from the former module-NFA result of six passes. Lower
bounds one and two, `|->`, and `|=>` are executable. Eight adjacent
range/repetition/NFA/control regressions pass after each change; the complete
268-driver targeted set passed after the ranged-antecedent and dynamic-wait
changes and before the direct goto extension.

Direct `[=m:$]` antecedents now share the process-owned attempt model without
reusing goto's occurrence-only endpoint policy. Once an attempt reaches its
minimum occurrence count, every later sample is an endpoint: a true sample
accepts another occurrence and a false sample extends the legal trailing
window. An independent per-start oracle exposed the former static-NFA result of
two pass actions instead of one. The executable exact counts are 1/13 for
overlapped pass/fail, 1/10 for nonoverlapped pass/fail, and 0/4 for lower bound
two. Twelve adjacent repetition/range/control tests and all 269 current
SVA-targeted drivers pass after this extension.

Direct unbounded consecutive antecedents use a distinct run-length producer:
the attempt may consume its start sample, every consecutive true sample at or
above the minimum publishes an endpoint, and the first false sample terminates
the attempt. This differs from goto's occurrence search and nonconsecutive's
trailing window. The former NFA produced five pass actions instead of the
oracle's one. Exact controlled results are `[*2:$]` pass/fail 1/2 for both
`|->` and `|=>`, `[*3:$]` 0/1, and `[+]` 2/4. The process counter is independent
of compile-time NFA expansion, so a direct 25,700,000-cycle antecedent now
compiles without raising `--assert-unroll-limit`; standalone exact endpoint
expansion still reports the limit. All 270 current SVA-targeted drivers pass.

The same producer now owns direct finite `[*m:n]` implication antecedents. It
publishes every endpoint from the lower through upper bound, then terminates
without an extra clock wait. A controlled `[*1:2]` run exposed the old NFA's
three pass actions where two were expected. Exact `|->` and `|=>` pass/fail
counts are both 2/5. Sixteen adjacent tests and the full 270-driver targeted set
pass after the finite-range extension.

Direct finite goto and nonconsecutive range antecedents now use their matching
process policies. `[->m:n]` publishes accepted occurrences from `m` through `n`
and ends at `n`; `[=m:n]` also publishes each trailing false sample while the
count remains in range, and an occurrence beyond `n` closes the attempt without
an endpoint. Controlled tests changed the old NFA goto pass count from 5 to 1
and nonconsecutive from 2 to 1. Eighteen adjacent tests and all 270 targeted
drivers pass.

## 2026-09-02 exact repetition and ranged-payload antecedent checkpoint

Direct exact `[*n]`, `[->n]`, and `[=n]` antecedents now share the process-owned
producers used by their finite/unbounded siblings. The parser represents an
exact repetition with no maximum child, not an explicit `max == min`; the first
extension exposed both an omitted exact classifier case and a null maximum
dereference. Controlled endpoint tests and the CRC-stream all-endpoint oracle
now pass, including exact nonconsecutive failure-tick counts 47/48/43.

A direct finite or unbounded ranged antecedent may now carry property-local
prefix payload and ordered endpoint match items into a fixed-linear consequent.
Each candidate endpoint allocates a fresh automatic frame, copies the prefix
payload, executes its match items only after the candidate condition succeeds,
and forks an independently rebound `|->` or `|=>` continuation. The regression
deliberately lets a later candidate overwrite the same source-level local while
an earlier delayed consequent is pending; both outcomes pass only if the frames
are independent. It also checks function match-item side-effect count and
unbounded-producer cancellation. Werror, style checks, adjacent local/range/
multiclock tests, and all 271 current targeted drivers pass.

## 2026-09-02 repeated-antecedent payload checkpoint

Direct exact, finite-ranged, and unbounded `[*]`, `[->]`, and `[=]`
antecedents now publish an automatic payload snapshot for every accepted
endpoint. A successful repeated operand executes its ordered match items before
the snapshot. Consecutive repetition stops on the first false sample, goto
publishes accepted occurrences, and nonconsecutive repetition also publishes
trailing false samples without re-executing match items.

Each endpoint starts an independently rebound fixed-linear consequence, so a
producer may continue updating its own property local while an earlier `|->` or
`|=>` child waits multiple clocks. The tests deliberately create this overlap:
sharing the parent local would make the earlier child read the later endpoint
and fail. Exact, finite, and unbounded occurrence forms have independent action
counts; asynchronous disable cancels the pending trailing endpoints. The
Werror build, 16 adjacent repetition/local/disable/control tests, and all 273
current SVA-targeted drivers pass.

## 2026-09-02 first-match antecedent checkpoint

A finite-range `first_match` with sequence match items may now be the antecedent
of `|->` or `|=>`. The attempt-owned search stops at its first successful
endpoint, executes the selected match items once, and enters a fixed-linear
consequence without leaving the automatic property frame. Assertion rejection
remains vacuous; cover rejection remains silent.

The behavior test starts two overlapping attempts that both select cycle 3,
while cycle 4 remains a legal but later candidate. Exactly two cover outcomes
and two nonvacuous assertion passes are produced. Property initializers capture
start values 1 and 2, and the delayed consequent records a sum of three, proving
that same-cycle endpoints do not merge or share payload. Twelve adjacent
first-match, local, range, task-diagnostic, disable, and OpenTitan-derived tests
pass with the Werror build.

## 2026-09-02 unbounded first-match and finite-within checkpoint

The attempt-owned first-match search now accepts an unbounded upper range when
its prefix and endpoint are single-cycle expressions. It waits through the
lower bound, evaluates each candidate once, stops on the first success, and
uses the existing disable epoch to prevent canceled searches from resuming.
The selected endpoint payload continues into fixed-linear overlapped and
nonoverlapped consequents.

Finite variable-length `within` no longer enters the set-valued NFA. A prototype
that expanded every inner placement into NFA branches produced exponential
state-equation cloning and reached about 32 GB on a small regression, so it was
removed. The accepted implementation creates one bounded process branch per
outer length, tracks the outer sequence and every legal inner placement, and
OR-reduces inner matches only within that outer window. Consequently one outer
window publishes one endpoint, while distinct outer lengths and overlapping
attempts retain their multiplicity. The executable gate checks cover-sequence
counts 1/2, two same-tick attempts, earliest-only cover property behavior,
overlapped/nonoverlapped assertion passes, one all-branches-exhausted failure,
and asynchronous cancellation. Unbounded, payload-bearing, multiclock, and
multi-range operands remain explicit boundaries.

## 2026-09-02 endpoint continuation and Observed lifetime checkpoint

The finite variable-length `within` schedule now publishes endpoint
continuations instead of directly hard-coding a property pass. Ordinary
properties consume the earliest endpoint, while cover sequences, implication
antecedents, and followed-by antecedents consume every outer endpoint. Each
antecedent endpoint clones the attempt-local frame and starts a detached
fixed-linear consequence. Finite exhaustion is vacuous for implication,
nonvacuously failing for followed-by, and silent for cover. Exact tests cover
mixed endpoint outcomes, nonoverlapped timing, cover multiplicity, property
local capture, asynchronous cancellation, and nested gating by an outer
implication.

Finite ranged `#-#` and `#=#` antecedents use the same continuation path. Their
first nonoverlapped endpoint originally disappeared even though the generated
C++ contained both child coroutines. The cause was a region abstraction leak:
`AstAwaitObserved` unconditionally set `VlProcess::deferredAssertionReport`, a
flag whose process-flush semantics belong only to deferred immediate
assertions. When the producer resumed to publish the next endpoint,
`flushDeferredAssertions()` killed the earlier SVA child while it was queued
for Observed. `AstAwaitObserved` now carries an explicit deferred-report bit;
only the deferred immediate assertion lowering sets it. Both followed-by
children complete, and the IEEE deferred flush/cancel tests remain green.

## 2026-09-02 sequence-or endpoint and joined-frame checkpoint

Fixed-linear sequence-`or` antecedents now use the same endpoint-continuation
contract as finite ranges and `within`. Each matching branch applies `|->`,
`|=>`, `#-#`, or `#=#` independently; equal endpoint times produce two outcomes,
unequal endpoint times retain both handoffs, and no matching branch produces one
vacuous implication result or one nonvacuous followed-by failure. Branch-local
property payload is copied before its consequence.

The first process lowering revealed that timing temporaries under a generated
`fork...join` were module-shared across overlapping assertion attempts. Marking
the fork for early taskification gave every branch an automatic coroutine frame,
but also exposed an overly conservative lifetime diagnostic for the joined
branches' shared match flag. V3Fork now passes writable captures by `ref` only
for taskified `join` branches, whose parent cannot outlive them; asynchronous
forks retain the original error. The focused SVA set passes, as do 33 of 34 fork
drivers; the remaining driver is blocked in the local environment by missing
`lz4.h` while compiling its FST runtime, before the changed semantics execute.

## 2026-09-02 multiclock sequence-or endpoint-domain checkpoint

The endpoint token for a fixed-linear sequence-`or` now includes its semantic
clock domain. This matters even when the payload and endpoint time are already
preserved: an unclocked implication or followed-by consequent inherits the
antecedent endpoint clock. Building one shared continuation before the branch
fork incorrectly bound both branches to the assertion's leading clock.

The lowerer now determines the terminal clock along each fixed-linear branch
and lowers an independent consequent for that branch before taskification. A
`#=#` regression starts at `clk0`, ends its two branches on `clk1` and `clk2`,
and observes the two consequent actions on the next respective branch-clock
edges. It checks exact multiplicity and completion-time sum, so a merged domain,
outer-clock fallback, or same-tick handoff cannot pass accidentally.

## 2026-09-02 unbounded followed-by EOS checkpoint

Direct `##[m:$]` antecedents now use the same all-endpoint producer for `#-#`
and `#=#` as for implication. Unlike vacuous implication, however, a
followed-by attempt that remains live at end of simulation is a nonvacuous
failure. The process registry already represents independent start attempts
and removes them on completion, asynchronous `disable iff`, or `$assertkill`;
the unbounded followed-by PExpr therefore installs an operator-specific final
action that consumes that exact live-attempt count.

The regression starts two overlapping `#-#` attempts and one `#=#` attempt,
then reaches EOS without an endpoint. Their user actions execute exactly 2/1
times. A fourth attempt is canceled asynchronously and produces no action.
This distinguishes per-attempt EOS delivery from both one assertion-wide
pending bit and stale process-registry entries. The Werror build, focused
strong/EOS/kill tests, style checks, and all 277 current SVA-targeted drivers
pass.

## 2026-09-02 finite-window truncation of unbounded within checkpoint

An inner `##[m:$]` does not require an unbounded runtime search when the outer
operand of `within` has a finite maximum endpoint. The within length analysis
now represents the inner maximum as unbounded, then caps the realized inner
lengths at each finite outer length. `realizeWithinLength` pins the cloned
unbounded delay to the selected finite length before the fixed-check schedule
is built. The existing `--assert-unroll-limit` still counts every resulting
inner length and placement.

The strengthened regression checks one fixed outer endpoint, two distinct
ranged outer endpoints despite many matching inner placements, one exhaustion
failure, and asynchronous cancellation. It also uses the same schedule as an
all-endpoint `|=>` and `#=#` antecedent, producing exactly two outcomes in each
case. An unbounded outer window remains a clean Unsupported boundary. The
complete current SVA-targeted regression passes 277/277 at this checkpoint.

## 2026-09-02 explicit sampled-value clock checkpoint

The value-change sampled functions now parse their IEEE `clocking_event`
argument, including `@(posedge clock)`, instead of accepting only Verilator's
historical bare-expression extension. A present but empty optional argument,
such as `$rose(data,)`, remains unclocked in the AST and therefore follows the
normal context-clock inference path.

The behavioral regression follows the 16.9.3 distinction directly: the current
sample is taken in the property evaluation time slot, while the explicit event
selects the most recent strictly prior sample. It covers default history before
the first event and a simultaneous property/history edge that must not become
its own prior sample. Explicit-clock counts are exactly 3/1/1/4 for
`$rose`/`$fell`/`$stable`/`$changed`; inferred-clock counts deliberately differ
at 2/1/2/3. The explicit counts are repeated in ordinary procedural code, and a
named clocking-block argument matches the direct event. The original parser
rejects all four standard explicit-event calls, so the regression also proves
that this is new language support rather than an existing behavior smoke test.
The Werror build, seven adjacent sampled-value/parser tests, repository C++
style/test-style/whitespace checks, and all 278 current SVA-targeted drivers
pass. The repository-wide Python lint gate still reports its pre-existing 254
Ruff findings outside this new driver.

## 2026-09-02 four-state lowering and runtime boundary checkpoint

The sampled-value pass now lowers `$stable(expr)` to case equality and lowers
`$rose(bit)`/`$fell(bit)` to the IEEE case-inequality plus case-equality
formulas. This makes the AST result unambiguously two-state and preserves the
required X-to-one, X-to-zero, and X-to-X distinctions for a future four-state
backend. `t_sva_sampled_fourstate` inspects the post-AssertPre tree for both
`EQCASE` and `NEQCASE`.

This was initially only a structural checkpoint because the generated payload
is two-state. A later hidden-mask implementation now makes the same source an
executable dynamic-X oracle with exact X-to-X, X-to-1, 1-to-X, X-to-0, and
0-to-0 counts. Dynamic Z remains beyond this checkpoint because `V3Tristate`
lowers it before the mask instrumentation sees the original assignment.

## 2026-09-02 direct finite-sequence outcome checkpoint

A finite multi-endpoint sequence used directly as a property no longer lets
the set-valued NFA merge or repeat branch rejects. Bounded endpoint paths are
expanded under `--assert-unroll-limit` and consumed by one process attempt: the
first successful endpoint publishes one property success, while complete path
exhaustion publishes one failure. Cover-sequence lowering remains separate and
continues to report all matches.

The strengthened consecutive-repetition test computes an independent sampled
history oracle for `a[*1:3] ##1 b`. Of 96 completed evaluation attempts, 31
succeed and 65 exhaust. Nine successful attempts contain two legal matching
endpoints, but their pass action still executes once, distinguishing property
outcome semantics from cover-sequence endpoint multiplicity. The Werror build
and the focused repetition, empty-sequence, nested-range, composite-property,
IEEE-core, and cover-sequence regressions pass.

## 2026-09-02 finite multi-cycle repetition checkpoint

A finite `[*m:n]` whose operand is a fixed multi-cycle sequence is expanded
into bounded fixed endpoint paths before process lowering. Its consumer remains
explicit: a direct property or consequent resolves once at the first matching
path, every antecedent endpoint starts its own consequent, and a cover sequence
publishes every endpoint. Each cover branch and property-disjunction branch
owns a cloned automatic payload frame. Path and repeated-site expansion are
both bounded by `--assert-unroll-limit`, with a dedicated diagnostic; an
unbounded multi-cycle operand remains Unsupported rather than entering the
static set-valued NFA.

`t_assert_multicycle_rep` checks two overlapping antecedent passes and no
failures, one consequent pass although its two- and three-repetition endpoints
both match, two direct-property passes, and three cover hits. A property-local
origin/saved payload is updated concurrently by attempts starting two clocks
apart and produces exactly two nonvacuous passes with no aliasing failure. The
Werror build and fourteen adjacent repetition, range, local-payload, NFA,
IEEE-core, and cover regressions pass.

## 2026-09-02 finite-within payload checkpoint

Finite-window `within` no longer rejects direct property-local match items.
Each realized placement clones the parent attempt locals into an automatic
branch frame, caches each candidate condition once, and runs its match items in
source order only after that candidate succeeds. The continuation selects the
copy that can legally flow out under IEEE 1800-2023 16.10. A sibling operand may
not read a local assigned by the other operand, and a local assigned by both
operands may not flow into a consequence; both cases now produce clean source
diagnostics rather than shared-storage behavior.

The executable oracle distinguishes the consumers. Direct property and
implication-consequent use produce one first-success outcome while executing
the three successful placement items, with exact call/sum pairs 3/4 and 3/19.
An implication antecedent publishes all three same-endpoint matches and carries
payload values 11, 12, and 11 into three independent consequences. The Werror
build, positive and negative `within` tests, and seven adjacent within/range,
intersect, local-payload, and IEEE matrix regressions pass. Unbounded outer
windows, nested nonlinear match-item topology, and multiclock operands remain
open. The later endpoint-token checkpoint below supersedes this checkpoint's
single-range implementation boundary.

## 2026-09-02 finite-intersect payload checkpoint

Finite `intersect` operands with a common fixed or ranged completion window now
use the shared bounded parallel-sequence scheduler rather than a set-valued NFA
merge. Every realized left/right path owns automatic local copies and a cached
candidate result. Ordered match items therefore execute once for each
successful operand path without aliasing an overlapping attempt. Direct
properties and implication consequents consume the first common success;
cover sequences and implication antecedents publish all common endpoints with
their branch payload.

The executable oracle observes left/right direct calls 2/2 with payload sums
2/22: IEEE 1800-2017 16.9.5 starts one evaluation thread for every finite-range
linear realization, and 16.10/16.11 executes an attached match item at every
nonempty endpoint of its syntactic subsequence. Only the equal-length successful
operand pair becomes the composite `intersect` endpoint. The oracle also sees
two cover endpoints with source sum 4, two consequence source threads with one
first-success outcome, and two antecedent consequences with payload sum 18. It
proves that a successful match item in the ultimately losing operand still
executes. Dedicated negative tests cover sibling reads, blocked flow-out,
expansion limit, and unsupported side-effect topologies. Nested nonlinear
composition and multiclock operands remain open.

## 2026-09-02 finite sequence-and payload checkpoint

Finite sequence-`and` with match items now shares the bounded parallel scheduler
with `intersect` and `within`, but its endpoint policy is distinct. Each operand
is evaluated independently into fixed/ranged endpoint threads. The coordinator
pairs successful left/right endpoints and publishes the later completion tick,
so a shorter operand stays satisfied while its peer continues. Operand match
items are not re-executed for every Cartesian pair.

The executable oracle distinguishes these layers: a one-by-two cover has two
matches with left/right source calls 2/1, while a two-by-two cover has four
matches with source calls 2/2. Direct and consequence attempts resolve once;
an antecedent publishes two consequences carrying endpoint-local values whose
sum is 19; a successful shorter operand still executes its item when the peer
later rejects; and two overlapping starts retain private payload. Dedicated
negative tests cover sibling reads, both-written flow-out, endpoint expansion,
and unbounded match-item topology.

## 2026-09-02 unbounded multi-cycle repetition checkpoint

`(a ##1 b)[*M:$]` now uses one automatic runtime producer per assertion
attempt instead of the static set-valued NFA or finite path expansion. Each
successful operand instance begins one clock after the previous endpoint.
Direct property and consequent consumers stop at the first endpoint at or
above M; antecedent and cover consumers continue and publish all later
endpoints. Every antecedent endpoint copies the current property-local frame
before its consequence forks, so a later repetition cannot overwrite an older
payload.

The focused oracle distinguishes all four consumers: three direct starts and
one gated consequent resolve once, while three overlapping antecedent/cover
starts publish 3+2+1 endpoints. Six payload snapshots pass independently, a
partial later repetition rejects cleanly, `|=>` retains six next-clock
outcomes, and asynchronous `disable iff` cancels suspended producers without
removing an already completed endpoint. Direct assertion and cover-property
consumers additionally accept a finite-range operand through exact-minimum path
expansion. The remaining unbounded gap is a multiple-endpoint operand used by
an antecedent or cover sequence; those all-endpoint consumers require a
branching worklist/token producer rather than the serial fixed-linear loop.

## 2026-09-02 endpoint-token follow-up checkpoint

The worklist boundary described above is now implemented for a finite
variable-endpoint operand under unbounded consecutive repetition. One queue
record carries due clock, state, repetition count, and all attempt locals, so
same-tick duplicate paths and later repetitions remain distinct for antecedent
and cover-sequence consumers. The strengthened unbounded regression checks
mixed pass/fail outcomes, payload snapshots, finite composite consequences,
and cancellation.

The bounded `within`/`and`/`intersect` scheduler now exposes an explicit
endpoint token containing completion offset, participant-thread identity, and
the local source map. Multiple finite range sites are accepted under the
existing expansion limit. Exact tests distinguish thirteen `within`
placements, twelve Cartesian `and` pairs, and four equal-window `intersect`
pairs. The endpoint analyzer reports valid, exceeds-limit, and unsupported
separately, preventing an oversized legal topology from being mistaken for an
unanalyzable one. General recursively nested nonlinear/multiclock endpoint
graphs remain open.

## 2026-09-02 recursive finite parallel endpoint checkpoint

The bounded endpoint plan now recurses through arbitrary finite trees composed
of sequence `and` and `intersect`. Linear/ranged leaves create source threads
once; an `and` node publishes every Cartesian endpoint pair at the later end
tick, and an `intersect` node retains every equal-endpoint pair. Composite
tokens concatenate participant identities and select the property-local source
that legally flows from the writing operand, so nesting does not replay source
match items or collapse same-tick multiplicity.

Two mixed-topology implication antecedents are exact behavioral oracles. An
`intersect` nested under `and` publishes two consequences carrying values that
sum to 53. An `and` nested under `intersect` publishes four consequences with a
payload sum of 106. Recursive sibling-read and both-written flow-out violations
receive IEEE 1800-2023 16.10 diagnostics, and the expansion cap is computed over
the complete tree. A disjoint fixed `intersect` with visible match items exposed
and fixed an early-return malformed-AST path: both source threads now execute,
then a single property exhaustion occurs at the final candidate tick.

The Werror build and ten focused positive, diagnostic, expansion-limit,
`within`, and unbounded-repetition regressions pass. Recursion through `within`,
unbounded operands, and multiclock endpoint graphs remains open and must not be
routed through the static NFA.

The same recursive producer is now covered by lifecycle oracles. An asynchronous
`disable iff` between the prefix and first candidate endpoint suppresses every
match item and consequence from the canceled attempt; after deassertion, the
next attempt publishes exactly two endpoints. Two independently suspended
`strong` recursive attempts execute the user EOS failure action exactly twice.
These extend the existing selective `$assertkill`, detached-child kill, and
strong NFA/PExpr multiplicity gates without adding an operator-specific cancel
path.

## 2026-09-02 fixed-linear Assertion VPI lifecycle checkpoint

Assertion VPI exact lifecycle callbacks now cover the payload-free fixed-linear
subset that ordinarily uses the static NFA. Under `--vpi`, those assertions are
routed after shared property and leading-clock normalization to the
identity-preserving PExpr backend; non-VPI builds retain the compact NFA fast
path. A manual-clock `req |-> ##2 done` oracle starts two overlapping attempts,
then produces one success and one failure with distinct original start times,
plus three vacuous and one disabled evaluation. Inline and no-inline/split
builds both pass the exact 5/1/1/3/1 callback counts.

The first implementation exposed a general visitor-lifetime defect: replacing a
named-property call with a fresh `AstPropSpec` allowed that replacement to be
visited twice. The second visit treated `AstSampled(AstPExpr)` as a new Boolean
property and nested another PExpr, which failed the AST integrity check. An
AssertPre-local processed marker now makes property-spec lowering idempotent;
explicit PExpr classifier guards remain as defensive ownership checks. Complex
NFA-only topologies still advertise a negative exact-attempt capability rather
than synthesizing callback identity from merged state bits.

## 2026-09-03 insufficient-history sampled-value checkpoint

Direct `$isunknown($past(expr, ticks, gate))` under `--fourstate` now uses two
parallel histories: the existing value pipeline and a one-bit validity pipeline
that advances under the identical sampled gate. Before the requested history
exists, lowering evaluates the IEEE 1800-2023 16.5.1 default sampled expression
rather than observing the two-state C++ initialization of the value pipeline.
Static declaration initializers are recursively substituted, uninitialized
four-state variables produce X, two-state variables produce zero, and nets
produce Z. The executable regression distinguishes all four cases and a skipped
gated sample.

This checkpoint began as a narrow default-history slice. Hidden unknown masks
now also preserve dynamically assigned X in valid samples for directly assigned
packed module variables, including arbitrary `$isunknown` and ordinary `$past`
comparisons in the implemented expression subset. Dynamic Z, task/formal and
broader storage, unsupported operators, DPI, and VPI still require expansion of
that mask contract. The Werror build and the focused four-state, `$past`,
sampled-value, immediate, core, and property regressions pass; the established
project gates remain the acceptance baseline.

## 2026-09-03 dynamic-Z storage checkpoint

Four-state shadow allocation now precedes `V3Tristate`. Procedural assignments
of Z constants to directly assigned packed module variables update parallel
value, unknown, and Z state; they no longer become persistent tristate drivers.
Actual nets retain enable-based tristate resolution. Case equality separates
ordinary data comparison from unknown and Z identity, so X and Z remain
distinct without exposing a Z literal to the later tristate pass.

The two executable oracles distinguish dynamic X from dynamic Z in assertion
truth, `$isunknown`, `===`, implication, cover, `disable iff`, valid sampled
history, and exact `$stable`/`$changed`/`$rose`/`$fell` counts. The compiler
Werror build plus fourteen directly affected four-state, tristate, sampled-value,
immediate, and property drivers pass. This is not yet a complete four-state
value model: compound Z-producing expressions and non-module storage remain
open.

## 2026-09-07 unbounded first-match suffix checkpoint

An open `##[N:$]` search may now feed a fixed linear multi-cycle suffix whose
sampling points contain ordered match items. The process backend creates one
bounded state token for each eligible range endpoint and queues its due tick,
suffix state, and complete automatic local frame. Tokens are processed in
launch order, so only the earliest completed candidate executes the outer
`first_match` item while overlapping assertion starts retain independent
payload.

The executable regression distinguishes fallback from a failed earlier
candidate, two adjacent attempts completing on the same tick, direct cover and
assert actions, implication antecedent and consequent consumers, lower bound
zero, and asynchronous cancellation followed by recovery. Branching and
variable-endpoint suffixes are deliberately not routed through this fixed-state
lowerer. A goto suffix first reproduced an internal assertion and now receives
the same clean IEEE 16.9.8/16.11 Unsupported diagnostic as other unbounded
nonlinear suffixes.

## 2026-09-07 throughout-goto multiplicity checkpoint

The project-common handshake form `start |-> valid throughout ready[->1]`
no longer uses a set-valued NFA state for its unbounded occurrence wait. Each
root start owns a process counter and active guard, so adjacent requests that
complete on the same ready sample publish two independent outcomes. A guard
drop rejects only its owning attempt, and `disable iff` terminates a suspended
search without leaving shared state behind.

The exact regression was written before the fix and initially observed one
pass where two were required. Its strengthened form captures values 11 and 22
in adjacent antecedent match items, changes the source before ready, and
requires endpoint match items to recover a sum of 33. It also checks ordinary
success, internal guard failure, same-tick ready, and cancel/recovery behavior.

## 2026-09-07 first-match ranged-consequence checkpoint

The OpenTitan ADC-style form `first_match(a ##[N:$] b) |=> ##[L:H] c`
now keeps the earliest antecedent endpoint and the bounded consequent search in
one process-owned attempt. Both a bare `first_match` antecedent and one carrying
match items use the same lowering; the former previously collided with generic
range expansion and could leave temporal AST below an ordinary expression.

The executable oracle distinguishes one successful bounded search, complete
range exhaustion, two overlapping roots, antecedent-local payload, and a
consequent endpoint match item. It also makes a later legal antecedent endpoint
observable and proves that `first_match` does not publish it.
