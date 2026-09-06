<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# IEEE 1800 SVA conformance test matrix

This file is the implementation and regression backlog for SystemVerilog
Assertions (SVA).  It is a test plan, not a statement that every listed feature
is already supported.  A row becomes complete only after its positive and
negative behavior is represented by an executable `test_regress/t/t_sva_ieee_*`
test and that test passes the targeted regression.

## Normative basis and source handling

- Primary edition: IEEE Std 1800-2023, Clause 16 (Assertions), Clause 20.12
  (assertion control tasks), Clause 20.13 (sampled value functions), and Clause
  39 (Assertion API).
- Detailed semantic cross-check: an authorized IEEE Xplore copy of IEEE Std
  1800-2017.  The Clause 16 subsection structure used below was checked against
  that official edition.  Tests that rely on changed 2023 wording must be
  rechecked against the 2023 PDF before implementation.
- Official access: [IEEE 1800-2023 standard page](https://standards.ieee.org/ieee/1800/7743/)
  and the [Accellera announcement of public IEEE Get access](https://www.accellera.org/news/press-releases/97-ieee-standards-association-and-accellera-systems-initiative-team-to-deliver-revised-systemverilog-standard-through-ieee-get-program).

No standard text is reproduced here.  Each row is an independently written
semantic summary and test intent.

## Execution contract

- Every runtime case has a deterministic clock/reset driver, labelled
  assertions, failure messages, and at least one `cover property` proving that
  the intended nonvacuous stimulus was reached.
- `PASS` means no failure action and the companion cover hits. `FAIL(1)` means
  exactly one labelled failure is expected. `HIT(n)` means an exact cover hit
  count. `ERROR` means compilation must reject the source with a diagnostic.
- Four-state cases must use four-state signals and explicitly drive X or Z.
- Cross-simulator cases should be run with the same source and stimulus on one
  commercial simulator when available.
- `S2` covers core dynamic-attempt/property semantics. `S3` covers multiclock,
  four-state edge cases, control, introspection, and project-facing integration.
- Priority `P0` blocks claiming support, `P1` is required for broad conformance,
  and `P2` covers uncommon or API-heavy behavior.

## Test points (160)

| ID | Clause | Topic | Executable case intent | Expected assert/cover result | Priority / stage |
|---|---|---|---|---|---|
| SVA-001 | 16.3 | Immediate assert pass | Evaluate a true expression in procedural code and count the pass action. | Assert PASS; pass action 1 | P0 / S2 |
| SVA-002 | 16.3 | Immediate assert fail | Evaluate a false expression and identify the labelled failure action. | FAIL(1) | P0 / S2 |
| SVA-003 | 16.3 | Immediate assume | Exercise passing and failing immediate `assume` statements in simulation. | One pass, one failure | P1 / S2 |
| SVA-004 | 16.3 | Immediate cover | Execute the immediate cover statement twice with one true expression. | HIT(1) | P1 / S2 |
| SVA-005 | 16.3 | Action block ordering | Mutate counters in pass/fail action blocks and check procedural ordering. | Pass/fail counters each 1 | P1 / S2 |
| SVA-006 | 16.3 | X/Z truth | Feed 1, 0, X, and Z to immediate assertions. | Only 1 passes; three failures | P0 / S3 |
| SVA-007 | 16.4 | Deferred `#0` pass/fail | Change an operand in one time slot and check observed-region reporting. | One pass, one failure | P0 / S3 |
| SVA-008 | 16.4 | Final deferred assertion | Check `assert final` after same-slot updates have settled. | PASS; companion cover reached | P0 / S3 |
| SVA-009 | 16.4.1 | Deferred report queueing | Execute one deferred assertion twice in one process without a flush point. | Two independently queued reports | P1 / S3 |
| SVA-010 | 16.4.2 | Deferred flush points | Terminate and suspend processes at defined flush points. | Stable deterministic report count | P1 / S3 |
| SVA-011 | 16.4.3 | Deferred outside procedure | Place deferred assertions in a continuous/structural context allowed by grammar. | PASS and HIT(1) | P1 / S3 |
| SVA-012 | 16.4.4 | Disable deferred assertion | Disable an assertion before its deferred report executes. | No failure action; disable cover hit | P1 / S3 |
| SVA-013 | 16.4.5 | Multiple processes | Trigger one deferred assertion from two independent processes in one slot. | Two independently queued reports | P1 / S3 |
| SVA-014 | 16.5.1 | Preponed sampling | Drive with NBA at a clock edge and prove the assertion sees the sampled old value. | PASS and HIT(1) | P0 / S2 |
| SVA-015 | 16.5.1 | Stable sampled snapshot | Modify an operand in active and NBA regions after sampling. | All attempts use one snapshot | P0 / S3 |
| SVA-016 | 16.5.2 | Explicit assertion clock | Use `@(posedge clk)` on a property without a default clock. | PASS and HIT(1) | P0 / S2 |
| SVA-017 | 16.5.2, 16.16 | Default clock | Declare default clocking and omit the property event. | PASS and HIT(1) | P0 / S2 |
| SVA-018 | 16.5.2, 16.16 | Missing clock | Instantiate a concurrent property with no resolvable clock. | ERROR | P0 / S2 |
| SVA-019 | 16.6 | Integral Boolean conversion | Test zero and nonzero multibit integral expressions as sequence elements. | One fail, one nonvacuous pass | P0 / S2 |
| SVA-020 | 16.6 | Four-state Boolean conversion | Test X-containing Boolean operands with `==`, `===`, and bare truth tests. | Exact pass/fail markers | P0 / S3 |
| SVA-021 | 16.7 | Single-cycle sequence | Match a Boolean sequence on one clock and miss it on another. | HIT(1); FAIL(1) | P0 / S2 |
| SVA-022 | 16.7 | Multiple simultaneous attempts | Start the same two-cycle sequence on adjacent clocks. | Both attempts pass; HIT(2) | P0 / S2 |
| SVA-023 | 16.7 | Overlapping outcomes | Make one active attempt pass while another active attempt fails. | One pass, FAIL(1) | P0 / S2 |
| SVA-024 | 16.7 | Sequence used as property | Assert a named sequence directly as a sequence property. | PASS and HIT(1) | P0 / S2 |
| SVA-025 | 16.7 | Parenthesized sequence | Compare nested parentheses with the equivalent unparenthesized sequence. | Identical HIT counts | P1 / S2 |
| SVA-026 | 16.7 | Sequence expression precedence | Mix `and`, `or`, concatenation, and repetition with explicit reference form. | Both forms match identically | P1 / S2 |
| SVA-027 | 16.7 | Sequence in event expression | Use a named sequence endpoint where sequence event use is legal. | Endpoint action executes once | P2 / S3 |
| SVA-028 | 16.7 | Illegal cyclic sequence reference | Declare directly and indirectly cyclic sequence dependencies. | ERROR for each cycle | P1 / S2 |
| SVA-029 | 16.9 | Fixed concatenation delay | Check `a ##2 b` with `b` true only at the exact endpoint. | PASS and HIT(1) | P0 / S2 |
| SVA-030 | 16.9 | Zero concatenation delay | Check `a ##0 b` requires both elements at the same sampled tick. | One pass, FAIL(1) | P0 / S2 |
| SVA-031 | 16.9 | Delay range first endpoint | Make `b` match at the lower bound of `##[2:4]`. | PASS and HIT(1) | P0 / S2 |
| SVA-032 | 16.9 | Delay range last endpoint | Make `b` match only at the upper bound of `##[2:4]`. | PASS and HIT(1) | P0 / S2 |
| SVA-033 | 16.9 | Delay range miss | Keep `b` false throughout a finite delay range. | FAIL(1); cover stimulus hit | P0 / S2 |
| SVA-034 | 16.9 | Unbounded delay | Match `##[2:$]` after several eligible clocks. | PASS and HIT(1) | P0 / S2 |
| SVA-035 | 16.9 | Parameterized fixed delay | Use a constant parameter as the cycle delay. | PASS and HIT(1) | P1 / S2 |
| SVA-036 | 16.9 | Parameterized delay range | Use constant parameters for both delay bounds. | Lower and upper endpoint covers hit | P1 / S2 |
| SVA-037 | 16.9 | Invalid negative delay | Supply a negative constant delay. | ERROR | P0 / S2 |
| SVA-038 | 16.9 | Invalid reversed range | Supply a finite range whose high bound is below its low bound. | ERROR | P0 / S2 |
| SVA-039 | 16.9 | Nonconstant delay | Supply a runtime variable where a constant delay is required. | ERROR | P0 / S2 |
| SVA-040 | 16.9 | Long delay storage | Match a delay crossing 31/32/33-cycle boundaries. | All three covers hit | P1 / S2 |
| SVA-041 | 16.9.2 | Consecutive exact repetition | Match `a[*3]` and fail when the middle sample is false. | One pass, FAIL(1) | P0 / S2 |
| SVA-042 | 16.9.2 | Consecutive repetition range | Match both lower and upper lengths of `a[*2:4]`. | HIT(2) | P0 / S2 |
| SVA-043 | 16.9.2 | Consecutive unbounded repetition | Complete `a[*2:$] ##1 b` at a later endpoint. | PASS and HIT(1) | P0 / S2 |
| SVA-044 | 16.9.2 | Zero consecutive repetition | Compose `a[*0]` with following elements and validate empty-match timing. | Reference-equivalent result | P0 / S2 |
| SVA-045 | 16.9.2 | Goto exact repetition | Match `a[->2]` with gaps between occurrences. | PASS and HIT(1) | P0 / S2 |
| SVA-046 | 16.9.2 | Goto repetition range | Match lower and upper occurrence counts of `[->2:3]`. | HIT(2) | P1 / S2 |
| SVA-047 | 16.9.2 | Goto unbounded repetition | Terminate `[->1:$]` through a following concatenated element. | PASS and HIT(1) | P1 / S2 |
| SVA-048 | 16.9.2 | Nonconsecutive exact repetition | Match `a[=2]` with gaps and trailing nonmatches. | PASS and HIT(1) | P0 / S2 |
| SVA-049 | 16.9.2 | Nonconsecutive repetition range | Exercise both accepted counts of `[=2:3]`. | HIT(2) | P1 / S2 |
| SVA-050 | 16.9.2 | Nonconsecutive unbounded repetition | Compose `[=1:$]` with an endpoint and force finite completion. | PASS and HIT(1) | P1 / S2 |
| SVA-051 | 16.9.2.1 | Empty match composition | Exercise legal empty sequence composition at the start, middle, and end. | Reference-equivalent HIT counts | P0 / S2 |
| SVA-052 | 16.9.2.1 | Degenerate sequence rejection | Put an always-empty sequence where the LRM requires nondegeneracy. | ERROR | P0 / S2 |
| SVA-053 | 16.8 | Named sequence declaration | Declare, instantiate twice, and prove independent arguments. | HIT(2) | P0 / S2 |
| SVA-054 | 16.8 | Untyped sequence formal | Pass scalar and packed expressions through an untyped formal. | Both covers hit | P0 / S2 |
| SVA-055 | 16.8.1 | Typed data formal | Pass `logic [6:0]` and reject incompatible actual usage as required. | Positive PASS; negative ERROR | P0 / S2 |
| SVA-056 | 16.8.1 | Sequence-typed formal | Pass a compound sequence into a `sequence` formal and preserve timing. | PASS and HIT(1) | P0 / S2 |
| SVA-057 | 16.8.1 | Property-typed formal | Pass a property through a property formal used by a containing declaration. | PASS and HIT(1) | P0 / S2 |
| SVA-058 | 16.8 | Positional actual arguments | Instantiate a sequence using all positional arguments. | PASS and HIT(1) | P1 / S2 |
| SVA-059 | 16.8 | Named actual arguments | Reorder named actual arguments and compare with positional form. | Identical HIT counts | P1 / S2 |
| SVA-060 | 16.8 | Default formal argument | Omit an actual that has a default and then override it. | Both variants pass | P1 / S2 |
| SVA-061 | 16.8 | Missing required actual | Omit a formal argument without a default. | ERROR | P0 / S2 |
| SVA-062 | 16.8.2 | Local variable formal flow | Pass a sequence local variable through an allowed formal direction. | Endpoint value and cover correct | P0 / S2 |
| SVA-063 | 16.9.3 | `$sampled` | Update a signal after the sampling edge and compare sampled/current values. | PASS and HIT(1) | P0 / S3 |
| SVA-064 | 16.9.3 | `$rose` one-bit | Exercise 0-to-1, X-to-1, and stable-1 transitions. | Exact true/false markers | P0 / S3 |
| SVA-065 | 16.9.3 | `$fell` one-bit | Exercise 1-to-0, X-to-0, and stable-0 transitions. | Exact true/false markers | P0 / S3 |
| SVA-066 | 16.9.3 | `$stable` four-state | Exercise stable 0, stable X, and X-to-known transitions. | Stable cases pass; change fails | P0 / S3 |
| SVA-067 | 16.9.3 | `$changed` four-state | Exercise known-to-X, X-to-known, and unchanged X transitions. | First two true; last false | P0 / S3 |
| SVA-068 | 16.9.3 | `$past(expr)` | Guard the first sample and compare one-cycle history. | PASS and HIT(1) | P0 / S2 |
| SVA-069 | 16.9.3 | `$past(expr,n)` | Check history depths 2, 31, 32, and 33. | HIT(4) | P0 / S2 |
| SVA-070 | 16.9.3 | `$past` gating | Use a gating expression and verify only gated clock ticks count. | Skipped samples do not shift; HIT(1) | P1 / S3 |
| SVA-071 | 16.9.3 | `$past` explicit clock | Sample history on a clock distinct from the containing property. | Explicit clock wins; HIT(1) | P1 / S3 |
| SVA-072 | 16.9.3 | `$past` insufficient history | Observe the standard default/X behavior before the requested history exists. | Four-state checks match LRM | P0 / S3 |
| SVA-073 | 16.9.4 | Global-clock past/future | Compare past and future sampled values around a declared global clock. | Exact forward/backward markers | P2 / S3 |
| SVA-074 | 16.9.4 | Global-clock edge functions | Exercise rising, falling, stable, and changed global-clock functions. | All four expected covers hit | P2 / S3 |
| SVA-075 | 16.9.5 | Sequence `and`, equal endpoints | Make both operands match with equal lengths. | PASS and HIT(1) | P0 / S2 |
| SVA-076 | 16.9.5 | Sequence `and`, unequal endpoints | Give operands different lengths and check completion semantics. | PASS at later required endpoint | P0 / S2 |
| SVA-077 | 16.9.5 | Sequence `and` partial failure | Let only one operand match. | FAIL(1) | P0 / S2 |
| SVA-078 | 16.9.6 | `intersect` equal endpoints | Make both operands end on the same sampled tick. | PASS and HIT(1) | P0 / S2 |
| SVA-079 | 16.9.6 | `intersect` unequal endpoints | Make both operands match but at different endpoints. | FAIL(1) | P0 / S2 |
| SVA-080 | 16.9.7 | Sequence `or` first branch | Match only the left branch. | PASS and left cover hit | P0 / S2 |
| SVA-081 | 16.9.7 | Sequence `or` second branch | Match only the right branch. | PASS and right cover hit | P0 / S2 |
| SVA-082 | 16.9.7 | Sequence `or` both branches | Match both branches at distinct endpoints and retain both matches. | HIT(2) | P0 / S2 |
| SVA-083 | 16.9.8 | `first_match` earliest endpoint | Provide several legal endpoints and record only the earliest match. | Earliest HIT(1); later HIT(0) | P0 / S2 |
| SVA-084 | 16.9.8 | `first_match` local payload | Capture a different local value at each candidate endpoint. | All payloads tied at the earliest endpoint; later endpoints excluded | P0 / S2 |
| SVA-085 | 16.9.9 | `throughout` pass | Hold a Boolean expression throughout a repeated sequence. | PASS and HIT(1) | P0 / S2 |
| SVA-086 | 16.9.9 | `throughout` internal failure | Drop the Boolean expression for one internal sample. | FAIL(1) | P0 / S2 |
| SVA-087 | 16.9.10 | `within` pass | Match a short sequence entirely within an enclosing sequence. | PASS and HIT(1) | P0 / S2 |
| SVA-088 | 16.9.10 | `within` boundary endpoints | Match the contained sequence exactly at both enclosing boundaries. | PASS and HIT(1) | P1 / S2 |
| SVA-089 | 16.9.10 | `within` escape | Start inside but end after the enclosing sequence. | FAIL(1) | P0 / S2 |
| SVA-090 | 16.9.11 | Nested sequence composition | Compose three named subsequences with parameter forwarding. | PASS and HIT(1) | P1 / S2 |
| SVA-091 | 16.10 | Per-attempt local initialization | Start adjacent attempts with different captured input values. | Both payload checks pass | P0 / S2 |
| SVA-092 | 16.10 | Local assignment match item | Assign a local variable at a sequence match and use it later. | PASS and captured-value cover hit | P0 / S2 |
| SVA-093 | 16.10 | Local update match item | Increment/update a local variable over repeated matches. | Final value equals match count | P1 / S2 |
| SVA-094 | 16.10 | Local isolation on branch | Give `or` branches different local assignments. | Winning branch payload only | P0 / S2 |
| SVA-095 | 16.10 | Local isolation on overlap | Interleave three attempts with distinct 7-bit payloads. | All three payload checks pass | P0 / S2 |
| SVA-096 | 16.10 | Illegal local variable access | Reference a local variable outside its permitted assertion scope. | ERROR | P0 / S2 |
| SVA-097 | 16.11 | Void function on match | Call a side-effecting function only when the sequence element matches. | Call count equals HIT count | P0 / S2 |
| SVA-098 | 16.11 | Task/subroutine timing restriction | Use a subroutine form forbidden in a sequence match item. | ERROR | P1 / S2 |
| SVA-099 | 16.11 | Match-item ordering | Combine local assignment and subroutine calls and check specified ordering. | Deterministic event log | P1 / S3 |
| SVA-100 | 16.12.1 | Property declaration/instantiation | Instantiate one property with two actual argument sets. | One pass and FAIL(1) | P0 / S2 |
| SVA-101 | 16.12.1 | Nested property formal | Forward a property actual through two declaration levels. | PASS and HIT(1) | P0 / S2 |
| SVA-102 | 16.12.2 | Sequence property completion | Assert a finite sequence property that succeeds and one that exhausts. | One pass and FAIL(1) | P0 / S2 |
| SVA-103 | 16.12.3 | Property negation | Negate true, false, vacuous, and pending property outcomes. | Exact four outcome markers | P0 / S2 |
| SVA-104 | 16.12.4 | Property disjunction | Make left-only, right-only, both, and neither alternatives succeed. | Three pass; FAIL(1) | P0 / S2 |
| SVA-105 | 16.12.5 | Property conjunction | Make both pass, then make each side fail independently. | One pass; FAIL(2) | P0 / S2 |
| SVA-106 | 16.12.6 | Property if/else | Select each branch on different attempts and validate outcomes. | Both nonvacuous covers hit | P0 / S2 |
| SVA-107 | 16.12.7 | Overlapped implication | Check consequent on the antecedent endpoint for `\|->`. | PASS and HIT(1) | P0 / S2 |
| SVA-108 | 16.12.7 | Nonoverlapped implication | Check consequent on the next tick for `\|=>`. | PASS and HIT(1) | P0 / S2 |
| SVA-109 | 16.12.7 | Vacuous implication | Keep the antecedent false and distinguish vacuous success from nonvacuous. | No failure; nonvacuous HIT(0) | P0 / S2 |
| SVA-110 | 16.12.7 | Multi-match antecedent | Produce several antecedent endpoints with mixed consequent outcomes. | Exact pass/failure counts | P0 / S2 |
| SVA-111 | 16.12.8 | Property `implies` | Exercise true/false/vacuous combinations of property implication. | Truth-table outcomes match | P1 / S2 |
| SVA-112 | 16.12.8 | Property `iff` | Exercise equal and unequal property outcomes. | Equal pass; unequal fail | P1 / S2 |
| SVA-113 | 16.12.9 | Overlapped followed-by | Check `#-#` begins the right property at the left endpoint. | PASS and HIT(1) | P1 / S2 |
| SVA-114 | 16.12.9 | Nonoverlapped followed-by | Check `#=#` begins the right property at the following tick. | PASS and HIT(1) | P1 / S2 |
| SVA-115 | 16.12.10 | Weak `nexttime` | End simulation before the next tick and validate weak pending outcome. | No failure; EOS marker | P0 / S2 |
| SVA-116 | 16.12.10 | Strong `s_nexttime` | End simulation before the next tick and validate strong failure. | FAIL(1) at EOS | P0 / S2 |
| SVA-117 | 16.12.10 | Ranged nexttime | Hit lower and upper endpoints and miss a finite range. | Two pass; FAIL(1) | P0 / S2 |
| SVA-118 | 16.12.11 | `always` finite range | Hold throughout a finite range, then inject an internal failure. | One pass; FAIL(1) | P0 / S2 |
| SVA-119 | 16.12.11 | `s_always` EOS | Compare weak/strong behavior when simulation ends during evaluation. | Strong/weak outcomes per LRM | P0 / S2 |
| SVA-120 | 16.12.12 | `until` variants | Compare `until`, `s_until`, `until_with`, and `s_until_with` endpoints. | Four labelled expected outcomes | P0 / S2 |
| SVA-121 | 16.12.13 | Finite `eventually` | Match at lower/upper bounds and exhaust the window. | Two pass; FAIL(1) | P0 / S2 |
| SVA-122 | 16.12.13 | Unbounded `s_eventually` | Start overlapping attempts and satisfy them at distinct future ticks. | All attempts pass; exact HIT count | P0 / S2 |
| SVA-123 | 16.12.13, 16.12.21 | Eventually at EOS | Compare weak and strong pending attempts before and inside the window. | Exact weak/strong EOS outcomes | P0 / S2 |
| SVA-124 | 16.12.14 | Asynchronous accept/reject | Exercise `accept_on` and `reject_on` between assertion clocks. | Immediate accept/reject outcomes | P0 / S3 |
| SVA-125 | 16.12.14 | Synchronous accept/reject | Exercise `sync_accept_on` and `sync_reject_on` only at assertion clocks. | Clock-aligned outcomes | P0 / S3 |
| SVA-126 | 16.12.15 | `strong(sequence)` | End with an unfinished sequence and require strong failure. | FAIL(1) at EOS | P0 / S2 |
| SVA-127 | 16.12.15 | `weak(sequence)` | End with an unfinished sequence and validate weak success behavior. | No failure at EOS | P0 / S2 |
| SVA-128 | 16.12.16 | Property `case` | Select every explicit item plus default across attempts. | All branch covers hit | P1 / S2 |
| SVA-129 | 16.12.17 | Legal recursive property | Use a guarded recursive property with finite stimulus completion. | Depth 0/1/2 complete after exactly 0/1/2 ticks | P1 / S2 |
| SVA-130 | 16.12.17 | Illegal recursion | Create unguarded or otherwise prohibited recursive property expansion. | ERROR | P0 / S2 |
| SVA-131 | 16.12.18 | Typed property formals | Pass integral, sequence, and property actuals through typed formals. | All covers hit | P0 / S2 |
| SVA-132 | 16.12.19 | Property local formal | Capture independent values in overlapping property attempts. | All payload checks pass | P0 / S2 |
| SVA-133 | 16.12.22 | Property nondegeneracy | Use legal empty-capable operands and illegal degenerate operands at sensitive sites. | Positive PASS; negative ERROR | P0 / S2 |
| SVA-134 | 16.13.1 | Multiclocked sequence concatenation | Transfer from a source clock to the first legal destination-clock tick. | PASS and HIT(1) | P0 / S3 |
| SVA-135 | 16.13.2 | Multiclocked implication | Use distinct clocks on antecedent and consequent properties. | PASS at resolved destination tick | P0 / S3 |
| SVA-136 | 16.13.3 | Clock flow through declaration | Propagate an outer clock into unclocked nested sequence/property declarations. | PASS and HIT(1) | P0 / S3 |
| SVA-137 | 16.13.3 | Conflicting clock flow | Supply incompatible explicit clocks where clock flow is prohibited. | ERROR | P0 / S3 |
| SVA-138 | 16.13.5-16.13.6 | Sequence `.triggered` | Observe a same-clock sequence endpoint for exactly its endpoint time. | Trigger HIT(1) only | P0 / S3 |
| SVA-139 | 16.13.5-16.13.6 | Sequence `.matched` | Carry a source-clock endpoint to the first destination-clock observation. | Matched HIT(1) only | P0 / S3 |
| SVA-140 | 16.13.6 | Empty match and methods | Apply endpoint methods to an empty match that must not activate them. | Triggered/matched HIT(0) | P1 / S3 |
| SVA-141 | 16.13.7 | Multiclock local initialization | Initialize locals at the semantic leading clock and verify later use. | Captured payload passes | P0 / S3 |
| SVA-142 | 16.14.1-16.14.4 | Concurrent directives | Run equivalent `assert`, `assume`, `cover`, and `restrict` property forms. | Directive-specific outcomes | P1 / S3 |
| SVA-143 | 16.14.5-16.14.6 | Procedural concurrent assertion | Instantiate a concurrent assertion conditionally in procedural code. | Attempt count equals executions | P1 / S3 |
| SVA-144 | 16.14.6.1 | Procedural assertion arguments | Prove each procedural assertion instance captures its argument values. | Independent payload checks pass | P1 / S3 |
| SVA-145 | 16.14.6.2-16.14.6.3 | Flush and glitch behavior | Trigger procedural assertions around same-slot glitches and flush points. | Deterministic report count | P1 / S3 |
| SVA-146 | 16.14.7 | Inferred value functions | Use inferred sampled-value functions in legal and illegal contexts. | Positive PASS; negative ERROR | P1 / S3 |
| SVA-147 | 16.14.8 | Nonvacuous evaluation | Separate vacuous success, nonvacuous success, and failure action counts. | Counts 1/1/1 | P0 / S3 |
| SVA-148 | 16.15 | `disable iff` current value | Change reset in NBA and prove disable uses the required unsampled/current value. | No false failure; cover hit | P0 / S3 |
| SVA-149 | 16.15 | Nested/default disable resolution | Combine declaration, instance, and default disable conditions. | Correct precedence and attempt cancellation | P0 / S3 |
| SVA-150 | 16.16-16.16.1 | Semantic leading clock | Exercise leading-clock inference for nested multiclocked compositions. | PASS or specified ERROR per form | P0 / S3 |
| SVA-151 | 16.17 | `expect` pass/fail/blocking | Run passing and failing expect statements and check process resumption. | One pass, FAIL(1), correct resume time | P1 / S3 |
| SVA-152 | 16.18 | Clocking block assertion | Reference sampled clocking-block inputs from a concurrent property. | PASS and HIT(1) | P0 / S3 |
| SVA-153 | 20.12 | `$assertoff` / `$asserton` | Turn new attempts off, retain required existing behavior, then re-enable. | Exact attempt/failure counts | P0 / S3 |
| SVA-154 | 20.12 | `$assertkill` | Kill all active attempts and prove they cannot later pass or fail. | Matured action count 0 | P0 / S3 |
| SVA-155 | 20.12 | Action control tasks | Toggle pass, fail, vacuous, and nonvacuous action execution independently. | Exact controlled action counts | P1 / S3 |
| SVA-156 | 20.12 | Assertion-list control | Apply level-0 exact assertion-identifier selection to one assertion without affecting its peer. | Selected/unselected counts differ as planned | P1 / S3 |
| SVA-157 | 39.3 | Assertion VPI static discovery | Enumerate assertion objects and verify names, kinds, scopes, and source data. | API inventory matches design | P1 / S3 |
| SVA-158 | 39.4 | Attempt/success/failure callbacks | Register callbacks and correlate them with three known assertion outcomes. | Exact callback counts/order | P0 / S3 |
| SVA-159 | 39.4 | Vacuous/disabled callback data | Distinguish vacuous success and disabled/aborted attempts through API data. | Exact reason/status fields | P1 / S3 |
| SVA-160 | 39.5 | Assertion API control | Disable, enable, and reset selected assertion instances through VPI. | Behavior matches system-task control | P1 / S3 |

Static Assertion VPI revalidation (2026-09-01): SVA-157 now has an executable
C++ VPI client in `t_sva_assertion_vpi`.  It verifies seven directive object
kinds, retained source hierarchy under normal module inlining, names, source
file/line/column, `vpiScope`, global and direct-instance iteration, and
`vpi_handle_by_name`; both this test and the no-client `--vpi` smoke pass.
Registration is now visible from a startup routine before the first model
evaluation. SVA-160 is partially executable as well: the same VPI client
disables and re-enables one selected assertion, kills a selected pending
attempt without affecting its peers, resets its statistics, and exercises all
eleven per-assertion control callback reasons. Callback time, assertion handle,
user data, remove, and release behavior are checked in inline and split
no-inline builds. SVA-158/SVA-159 are now executable for immediate assertions,
direct concurrent assertions, and process-backed PExpr assertions: each start
returns an attempt record with its simulation start time, delayed success and
failure correlate with that same record, and vacuous and disabled evaluations
have distinct callback reasons. The dynamic test overlaps delayed attempts and
checks exact 4-start/1-success/1-failure/2-vacuous/1-disabled counts. A second
payload-free fixed-linear test, normally owned by the static NFA, is routed to
the process backend under `--vpi` and checks 5-start/1-success/1-failure/
3-vacuous/1-disabled with two overlapping `|-> ##2` attempts. Ordinary builds
retain the NFA fast path; complex NFA-only assertions cleanly reject lifecycle
callback registration because their set-valued state does not yet retain exact
root-attempt identity. Assertion reset, assertion-step callbacks, and exact
callbacks for those remaining NFA topologies remain open.

## Implementation order and gates

1. Implement all `P0 / S2` rows first.  During development, run only the
   affected `t_sva_ieee_*` group plus existing `t_property_*`, `t_assert_*`, and
   `t_sequence_*` regressions.
2. Implement `P1 / S2`, then run the complete S2 matrix with at least one
   alternate random seed for tests containing overlapping attempts.
3. Implement common `P0 / S3` in this order: four-state sampling, EOS semantics,
   disable/control, Assertion API, and preservation of the supported linear
   cross-clock paths.
4. Implement remaining common `P1/P2` rows and run the same sources on an available
   commercial simulator.  Record genuine standard ambiguities separately from
   implementation defects.
5. Implement general nonlinear multiclock composition and uncommon remaining
   sequence-method combinations last; neither may regress the existing linear
   handoff or `.triggered`/`.matched` behavior.
6. Only after all targeted SVA tests pass, run `make test`; then run the selected
   external RTL+UVM repositories' native assertions and cover properties without
   editing those properties to fit Verilator.

## Completion record

For each implemented group, append the exact command, Verilator revision,
platform, elapsed time, pass/fail count, and any commercial-simulator comparison.
Do not mark a row complete merely because it parses; assertion and cover outcomes
must be observed and checked.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: implemented
  SVA-001 through SVA-080 as 11 `t_sva_ieee_a_*` groups.  Normal harness runs
  passed 10 groups (two executable groups and eight expected-diagnostic groups).
  Sixty test-point behaviors passed and 19 illegal/unsupported points produced
  stable diagnostics without an internal error.  This initial checkpoint found
  an SVA-010 process-resumption flush defect; SVA-010 and SVA-012 have since
  been fixed and revalidated below.  No commercial-simulator comparison was
  run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: revalidated the
  following repaired behavior with normal harness runs.  All four groups passed
  (4/4); the elapsed harness times were 0 s, 2 s, 2 s, and 2 s respectively.

  | Regression command | Revalidated IDs | Checked outcome | Status |
  |---|---|---|---|
  | `LC_ALL=C LANG=C VERILATOR_ROOT=$PWD test_regress/t/t_sva_ieee_a_deferred_flush.py` | SVA-010, SVA-012 | Event-control resumption and `disable assertion_identifier` each cancel the pending report: `seen_010=0`, `seen_012=0` | PASS |
  | `LC_ALL=C LANG=C VERILATOR_ROOT=$PWD test_regress/t/t_sva_ieee_b_seq.py` | SVA-083, SVA-085, SVA-087, SVA-088, SVA-090 | `first_match`, `throughout`, both `within` boundary forms, and three-level named-sequence forwarding each hit exactly once | PASS |
  | `LC_ALL=C LANG=C VERILATOR_ROOT=$PWD test_regress/t/t_sva_ieee_b_local.py` | SVA-097, SVA-099 | Void match function called once; ordered assignment/call produced one call with captured value 25 | PASS |
  | `LC_ALL=C LANG=C VERILATOR_ROOT=$PWD test_regress/t/t_sva_ieee_b_property.py` | SVA-107, SVA-108, SVA-110, SVA-113, SVA-114 | Overlapped/nonoverlapped implication hits 1/1; multi-match consequent pass/fail 1/1; followed-by hits 1/1 | PASS |

  No commercial-simulator comparison was run in this revalidation.

- Tracking audit at this checkpoint: the matrix contains exactly 160 unique
  rows, SVA-001 through SVA-160, with no missing or duplicate IDs.  The
  `t_sva_ieee_a_*.v` and `t_sva_ieee_b_*.v` sources collectively reference all
  160 IDs, with no missing or out-of-range ID.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: expanded
  `test_regress/t/t_sva_ieee_[ab]_*.py` and executed every resulting driver as
  `LC_ALL=C LANG=C VERILATOR_ROOT=$PWD <driver>`, in four-way batches.  The
  final normal-mode run completed in approximately 50 s and passed all 34
  groups (34 PASS, 0 FAIL).  The SVA-098 illegal timing-task diagnostic golden
  points to source line 8 and passes.  SVA-126 was upgraded from an unsupported
  lint test to executable behavior: its start cover hits exactly once and its
  unfinished `strong(sequence)` produces exactly one expected EOS failure
  marker.  No commercial-simulator comparison was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: after the
  dynamic named-sequence and `first_match` payload changes, reran every
  `test_regress/t/t_sva_ieee_a_*.py` and `t_sva_ieee_b_*.py` driver in four-way
  batches.  Result: 34 PASS, 0 FAIL.  New exact checks include earliest
  `first_match` payload selection, one endpoint-function evaluation per
  candidate, cancellation without zombie attempts, two overlapping same-tick
  outcomes, direct/nested/repeated named-sequence local capture, and two calls
  through an outer-property/inner-property/sequence chain. Unsupported
  composite payload and explicit sequence-local initializer shapes produce
  stable IEEE-clause diagnostics with no internal error. No commercial
  simulator comparison was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: implemented and
  behavior-checked three additional Stage 2 groups. Exact empty-match
  concatenation now follows 16.9.2.1 rather than treating `[*0]` as Boolean
  true; the executable test checks `empty ##1 seq`, `seq ##1 empty`, the
  never-match `empty ##0 seq` branch, and the reduced timing of an empty-only
  `|=>` antecedent. An empty-only `|->` antecedent now produces the required
  16.12.22 user error. Unbounded goto repetition and finite/unbounded
  nonconsecutive ranges preserve the tested suffix endpoints: SVA-047 hit 1,
  SVA-049 hit 2, and SVA-050 hit 1. Same-start sequence-`or` now initializes a
  property local once per attempt and clones its value into two independent
  branch frames; the new test checks 2 branch hits without duplicate
  initializer calls. The wider assertion/property/sequence/SVA run covered 218
  drivers; after converting two stale expected-failure drivers to their new
  supported behavior, all 218 passed. Five directly modified timing regressions
  also passed. Delayed/general branch payload and multiplicity across
  overlapping static-NFA attempts remain open; this entry
  does not claim complete SVA conformance. No commercial-simulator comparison
  was run.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: implemented
  zero-min goto and nonconsecutive range concatenations by preserving separate
  empty, zero-count trailing-`!expr`, and positive-count branches. The
  executable SVA-051/SVA-052 test checks exact cover action counts 3 and 2,
  plus the 16.9.2.1 boundaries that `empty ##0 seq` never matches while
  `empty ##1 seq` shifts to the current tick. A zero-min repetition used
  directly as an implication consequent now produces the required 16.12.22
  degenerate-sequence user diagnostic instead of an unsupported warning.
  Exact-zero goto/nonconsecutive and unbounded-zero goto concatenations are
  checked in the same executable test; direct exact-zero property expressions
  receive the same 16.12.22 diagnostic. Sixteen focused
  repetition/empty/diagnostic drivers passed. Multi-cycle repeated operands and
  general payload/multiplicity remain open. No commercial-simulator comparison
  was run.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: revalidated all
  36 `t_sva_ieee_[ab]_*.py` drivers after property `local input`, gated and
  explicitly clocked `$past`, and finite fixed-linear sequence-`or` payload
  lowering. Result: 36 PASS, 0 FAIL. SVA-132 now behavior-checks two adjacent
  attempts capturing different actual values through `##2`. The upgraded
  sequence-`or` regression makes a delayed branch and a same-start branch finish
  together, then checks exactly two cover actions, two match-item calls, and
  payload sum 3. Seven directly related SVA/property/sequence drivers also
  passed. The AXI4 AVIP integration gate completed 65 writes and 65 reads with
  130/130 pass in 245.45 s walltime (94.45 s CPU), below the 270 s gate. No
  commercial-simulator comparison was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: revalidated all
  39 A/B drivers after adding unbounded ordinary-consequent search, finite
  ranged-antecedent endpoint publication, and a multiclock cover-sequence `or`
  path. Result: 39 PASS, 0 FAIL. Focused tests prove two ranged antecedent
  endpoints start two consequents, two overlapping unbounded searches complete
  independently, disable cancels a pending search, and two OR branches ending
  on different clocks execute two actions with the exact endpoint-time sum.
  The OR test also guards a general AST invariant fix preventing assertion-on
  guard hoisting from replacing a fork's required begin branch. No commercial-
  simulator comparison was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: added a dedicated
  process-backed `$assertkill` gate. A pending property-local/ranged coroutine
  is destroyed with no action; after `$asserton`, an equivalent un-killed
  attempt executes exactly one failure action. Runtime registration uses RAII,
  KILL disables outside the registry lock, and a generation snapshot covers
  the pre-registration fork window. Ten focused control/PExpr/until/multiclock
  drivers pass, including the legacy no-timing immediate-control link test. No
  commercial-simulator comparison was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded SVA-156
  from an expected selector gap to executable level-0 assertion-list behavior.
  Two exact assertion identifiers maintain independent runtime state; a
  multi-target list controls both, and a later context-wide `$asserton`
  overrides preceding selective OFF state. A selective `$assertkill` destroys
  only the named live PExpr attempt while its peer reaches exactly one failure
  action. Eleven directly affected control/local/multiclock drivers pass.
  A subsequent elaboration-time hierarchy pass extends the same state model to
  relative and absolute scope names, generated arrays, child-origin controls,
  and runtime levels 0/1/2. Unknown targets produce a user diagnostic instead
  of reaching a malformed post-error AST.
  After adding global UNIQUE/UNIQUE0/PRIORITY type control, all 39 A/B drivers
  plus the complete assertion-control regression group pass (61 focused
  drivers, no internal errors). The hierarchy test passes in both the normal
  inlined model and `--fno-inline`; the latter enumerates every real
  `AstVarScope` instance rather than using one arbitrary scope from a shared
  module definition. The AXI4 AVIP 130-transaction gate remains 130/130 in
  250.93 s real time.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: implicit
  `unique`, `unique0`, and `priority` checks now own the same per-instance
  `VlAssertionState` used by explicit assertions. Hierarchical level/list
  selection and assertion-type masks independently control sibling instances.
  Inlined and `--fno-inline` regressions validate exact report multiplicity by
  time, instance, and type without imposing a scheduler-specific report order.
  All 39 A/B drivers plus 22 `t_assert_ctl*` drivers pass (61 PASS, 0 FAIL).

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded
  SVA-151 from an expected parser rejection to executable `expect` behavior.
  Passing and failing fixed-delay attempts resume at the exact completion
  clock; a false implication antecedent succeeds vacuously without waiting for
  its consequent; finite `##[1:3]` waits for the earliest match or the final
  failed endpoint. An NBA visibility check proves the action and following
  statement resume after Observed, and two concurrent automatic task calls
  retain distinct argument values. The two focused drivers and the complete
  36-driver A/B suite pass. General nonlinear `expect` properties remain open.
  No commercial-simulator comparison was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded
  SVA-138 through SVA-140 from method-lookup diagnostics to executable endpoint
  behavior. `.triggered` becomes true at the source endpoint, remains true
  across `#0` in that time slot, and clears when time advances; an empty
  sequence never triggers. `.matched` retains a source endpoint until exactly
  the first subsequent destination clock. A source endpoint simultaneous with
  a destination edge is not consumed early. The complete 38-driver A/B suite
  passed (38 PASS, 0 FAIL). No commercial-simulator comparison was run in this
  entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded
  SVA-134, SVA-135, SVA-136, and SVA-141 to executable behavior. A focused
  multiclock regression distinguishes possibly-overlapping `##0`/`|->` at
  time 5 from strict `##1`/`|=>` at time 9, carries two independent local
  payloads to one destination tick (two calls, sum 3), cancels one suspended
  attempt with `disable iff`, preserves destination-clock flow through an
  additional `##1` tail, and verifies left-to-right clock override. SVA-136 now
  uses real nested unclocked sequence/property declarations instead of an
  `always` counter. Illegal cross-clock `##2`, missing semantic-leading-clock,
  and nonlinear multiclock paths have stable user diagnostics with no internal
  error. The complete 39-driver A/B run passed (39 PASS, 0 FAIL); logs are in
  `/tmp/sva_ab_final.PL0ieG`. No commercial-simulator comparison was run.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: revalidated all
  39 A/B drivers after multiclock precision, sampled-history, semantic-leading-
  clock, and finite-range consequent changes; result 39 PASS, 0 FAIL. The
  focused clock/history/project set passed 13 of 13 drivers, including the
  OpenTitan TL-UL payload extraction. The destination-clock `$past` check makes
  source and destination histories intentionally different. A new standalone
  regression uses `timeunit 1ns` and `timeprecision 1ps` to prove strict
  handoff accepts the 1.2 ns destination tick after rejecting a simultaneous
  1.1 ns tick. Finite range support is deliberately limited to first-success
  ordinary consequents; all-endpoint cover sequences, ranged antecedents,
  ranged match items, and nonlinear multiclock composition remain open. No
  commercial-simulator comparison was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened
  SVA-113/SVA-114 with fixed two-tick sequence antecedents. Executable checks
  distinguish `#-#` endpoint timing from `#=#` next-clock timing and require
  exact one-shot failures for a missing antecedent step and a false right
  property. Variable-length and sequence-`or` antecedents retain explicit
  diagnostics because their endpoint multiplicity needs the dynamic outcome
  model. All 39 A/B, 22 assertion-control, and three followed-by drivers pass
  (64 PASS, 0 FAIL, no internal errors). Named-sequence event controls also
  pass exact/ranged goto repetition against procedural reference counts.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened
  SVA-141 with a named sequence that combines a declaration initializer and
  an explicit leading clock. The actual value changes from 1 on the enclosing
  `clk0` edge to 9 on the destination-only `clk1` edge; the cover and match-item
  checks accept only the value 9. This found and fixed a parser omission in the
  standard `assertion_variable_declarationList clocking_event sequence_expr`
  combination. The multiclock test and four adjacent local/sequence/project
  regressions pass without internal errors.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: added an exact
  diagnostic regression for sequence endpoint-method restrictions. It checks
  that a sequence instance with an `input` local-variable formal cannot use an
  endpoint method (16.8.2), and that `.matched` cannot appear inside either
  `$sampled` or `$past` (16.13.6). The new negative driver and the three
  existing positive/unsupported endpoint-method drivers pass. An ordinary
  typed sequence formal whose actual is automatic remains legal SystemVerilog
  but Unsupported until endpoint monitors have per-call dynamic lifetime.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: revalidated
  SVA-106 and SVA-128 with executable process-backed property `if`/`case`
  outcomes. The focused test selects both `if` branches, every explicit case
  item, a delayed default, and a no-match/no-default path; it also checks a
  selected failure and two distinct attempts completing on one tick. Exact
  pass/fail/cover counts pass. Additional checks complement a selected
  immediate failure, a selected immediate success, a delayed failure, and a
  vacuous implication success under `not`; assert and cover counts are exact.
  The generated model remains 0.170 MB. Nonlinear property-control shapes
  remain explicitly Unsupported.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: added an exact
  vacuity-control regression for direct and named single-cycle implications.
  Both `$assertvacuousoff` and `$assertvacuousoff(0)` suppress false-antecedent
  pass actions while retaining one nonvacuous action. Property formal defaults
  now also require exact assertion-pass and cover counts. Bounded `eventually`
  with a pass action remains process-backed so weak EOS success and overlapping
  outcomes retain attempt identity. The 254 directly related
  `t_assert*`/`t_prop*`/`t_sequence*`/`t_sva*` drivers close with no failures;
  the two temporal ownership tests were rerun after the final route correction.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: extended the
  SVA-138/SVA-144 boundary with executable dynamic-lifetime behavior. Three
  concurrent automatic task calls wait on `seq(actual).triggered`; two enabled
  instances complete independently with exact hit count two and payload sum
  three, while the disabled instance never completes. Procedural concurrent
  assertions executed from an `always` block now register once at their
  explicit property clock, capture an automatic local before it is overwritten,
  and preserve `##1` timing. The focused test reports three passes and zero
  failures; inferred-clock procedural reference tests remain on their existing
  fast path. The complete 39-driver A/B matrix passes after the ownership split.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: removed the
  assertion-specific edge-only restriction for clocking events. The new
  `t_assert_seq_clocking_changed` regression observes exactly six value changes
  through a direct property, a named sequence property, and a sequence event
  control. Related invalid-clock/reference diagnostics and `t_debug_emitv`
  also pass without internal errors.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded the
  sampled-disable regression from an Unsupported diagnostic to executable
  attempt behavior. An unbounded strong-eventually attempt canceled by
  `disable iff ($sampled(cancel))` produces no outcome or stale EOS record;
  a later attempt passes exactly once. All 263 directly related assertion,
  property, sequence, sampled-history, expect, and SVA drivers pass.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened
  sequence conjunction coverage with exact endpoint timing. Fixed-linear
  operands of unequal length now share an offset-indexed attempt plan; three
  overlapping property-local captures pass independently, and rejecting left
  or right operands report at the first impossible sampling tick rather than
  waiting for the peer. The same exact checks pass without local payload,
  closing the static done-latch loss. The 45-test IEEE A/B plus focused
  conjunction/NFA/OpenTitan payload batch passes with no internal errors.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: expanded the
  SVA-138 automatic-lifetime regression to a compound wait. A per-invocation
  `.triggered` event is awaited directly and the complete `&& gate` expression
  is rechecked in the endpoint slot. The first endpoint with a false gate does
  not complete; the second endpoint produces one exact hit and payload value.
  Direct waits and the adjacent method-restriction diagnostics remain green.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: revalidated the
  complete 266-driver assert/property/sequence/SVA targeted set after moving
  fixed-linear property OR to per-attempt process lowering (266 PASS, 0 FAIL).
  SVA-126 now additionally proves EOS multiplicity: two overlapping unfinished
  `strong(sequence)` attempts execute two user failure actions, while a third
  pending attempt removed by selective `$assertkill` executes none. Runtime
  process counting is per assertion instance and compiled successfully in both
  timing and no-timing regression models. No commercial-simulator comparison
  was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: extended
  process-backed property OR with simple finite ranged-delay branches and reran
  the complete 266-driver assert/property/sequence/SVA targeted set (266 PASS,
  0 FAIL). Two adjacent attempts choose different endpoints of `##[1:2]` and
  complete on the same tick with two exact pass actions. A separate all-false
  case waits through `##[1:2]` and `##[1:3]`, then emits one failure only after
  the longer branch is exhausted. Compile-time endpoint expansion is bounded by
  `--assert-unroll-limit`. No commercial-simulator comparison was run in this
  entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: added a negative
  boundary regression for a property-OR ranged branch larger than
  `--assert-unroll-limit`. Verilator now emits one clean Unsupported diagnostic
  and replaces the invalid lowering path, rather than silently returning the
  expression to the static NFA. The diagnostic test plus the finite-range OR,
  ordinary NFA-composition, and repetition-limit regressions pass without an
  internal error.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: added executable
  property-local tests for a finite range nested in both the prefix and endpoint
  of a fixed concatenation. The decisive case makes the lower range endpoint
  match and then fail its suffix, while the upper endpoint completes; two
  adjacent starts must produce exactly two passes and no failures. The new
  behavior test, the retained branch-local match-item Unsupported diagnostic,
  eight adjacent range/NFA/multiclock tests, and distribution style/whitespace
  checks all pass. No commercial-simulator comparison was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: extended the
  finite endpoint paths with branch-private property locals and ordered match
  items. One test deliberately writes the left OR branch's local before the
  right branch reads its own value in the same sampling tick; the expected two
  passes and zero failures distinguish private frames from shared storage.
  Nested range endpoints also assign a local consumed by their suffix. The
  repeated payload-bearing variable-endpoint form remains a clean Unsupported
  diagnostic. Six adjacent OR/NFA/local tests pass without internal errors.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: revalidated the
  complete assert/property/sequence/SVA targeted set after branch-private
  match-item lowering (267 PASS, 0 FAIL). Compiler Werror build and all five
  distribution checks (`cppstyle`, header compilation, portability, Python
  test style, and whitespace) also pass. No commercial-simulator comparison
  was run in this entry.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: added bounded
  consecutive repetition of a finite variable-endpoint, match-item-bearing
  sequence to the process endpoint expansion. The test checks two overlapping
  captured attempts, two exact passes, zero failures, and the completion-cycle
  sum (15), which locks the `##1` boundary between repetitions. Both endpoint
  path count and total repeated sites honor `--assert-unroll-limit`; the
  corresponding unbounded payload form remains a clean Unsupported diagnostic.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: corrected the
  inclusive finite-range endpoint count at the unroll boundary and added a
  dedicated nested-expansion limit diagnostic. A cumulative fixed schedule of
  two individually legal 1,073,741,824-cycle delays is now rejected cleanly
  before signed offset arithmetic can overflow. The direct and nested range
  positive tests and the diagnostic regression pass without internal errors.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: added an
  asynchronous `disable iff` EOS test for a process-backed explicit-strong
  sequence. The disable edge occurs between assertion clocks and simulation
  ends before the next clock; the registered attempt is actively canceled and
  executes zero EOS failure actions. `$assertkill`, local payload, and existing
  disable regressions remain passing.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: final targeted
  revalidation completed 268 PASS, 0 FAIL across every matching
  assert/property/sequence/SVA/past/expect driver. Werror build, no-timing
  handling, and all five distribution/style checks pass. Fresh project gates
  pass with Fastfwd `tc001`/`tc0f1`, AXI Matrix, and AXI4 AVIP 65 writes plus
  65 reads (130/130) in 223.50 s real time, below the 270 s gate. This record
  does not convert expected-Unsupported or compile-smoke matrix rows into full
  semantic conformance.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened the
  executable Clause 16.9 endpoint checks used by SVA-029 through SVA-046.
  `t_cover_sequence` now proves all-endpoint multiplicity for a 300-cycle
  bounded delay against an independent history oracle, a nested two by two
  finite range against four exact paths, and exact/ranged/unbounded goto
  repetition against procedural occurrence counters. The wide form is a
  constant-size per-attempt loop rather than a 300-branch AST expansion; the
  nested form has branch-private coroutine state. A 40 by 40 expansion exceeds
  `--assert-unroll-limit` and receives the expected dedicated `COVERIGN`
  diagnostic. Ten directly affected drivers pass, along with distribution
  cppstyle and whitespace checks. No commercial-simulator comparison was run
  for this checkpoint.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: extended bare
  cover-sequence endpoint publication to exact/ranged/unbounded nonconsecutive
  repetition. Independent per-start occurrence counters validate both accepted
  occurrence endpoints and every trailing nonoccurrence endpoint. The focused
  eleven-driver repetition/range/payload/control set passes without an internal
  error.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: added
  per-invocation automatic `.matched` monitors. Three parallel task calls retain
  independent typed actuals and pending events. The source and destination use
  the same posedge clock, proving that an endpoint published at time 5 is not
  retroactively consumed until time 7; two enabled calls give exact hit, payload,
  and time sums of 2, 24, and 14. The automatic test plus eight adjacent
  sequence-method, diagnostic, event-control, OpenTitan payload, and cover
  endpoint drivers pass. No commercial-simulator comparison was run for this
  checkpoint.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: routed
  payload-free `##[m:$]` implication antecedents from the set-valued NFA to a
  per-attempt endpoint producer. One start produces two endpoints; exact action
  counts are pass=1, fail=1, cover=1 for both `|->` and `|=>`. The nonoverlapped
  path forks each delayed consequent so it cannot block publication of the next
  antecedent endpoint. Eight adjacent range/repetition/NFA/multiclock tests pass.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: changed automatic
  endpoint wait lowering to collect all dynamic events owned by one `wait`
  statement before generating its event control. Compound `.matched && guard`
  and mixed `.triggered || .matched` expressions now wake on every participating
  per-invocation event and re-evaluate the full condition in the endpoint time
  slot. The automatic test and eight adjacent wait/event/method regressions pass.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: revalidated all
  268 assert/property/sequence/SVA/past/expect drivers after unbounded ranged
  antecedent and multi-event automatic wait lowering (268 PASS, 0 FAIL).

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: routed direct
  `[->m:$]` implication antecedents to a per-attempt occurrence producer. The
  old module NFA emitted six pass actions where an independent per-start oracle
  expected one. Exact lower-bound-one counts are pass/fail=1/3 for both `|->`
  and `|=>`; lower bound two produces one failure. The focused eight-driver
  goto/nonconsecutive/range/NFA/control set passes.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded SVA-050
  with a direct `[=m:$]` implication-antecedent oracle. After the minimum
  occurrence, each occurrence and trailing non-occurrence publishes an
  independent endpoint. The old static NFA emitted two pass actions where the
  per-start oracle expected one; the process lowering now produces exact
  `|->` pass/fail 1/13, `|=>` pass/fail 1/10, and lower-bound-two 0/4. Twelve
  focused drivers and the expanded 269-driver SVA-targeted set pass.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded SVA-043
  with direct unbounded consecutive implication antecedents. Per-attempt
  run-length state consumes the start sample, publishes every endpoint at or
  above the minimum, and terminates on the first false sample. The old NFA gave
  five pass actions instead of one; controlled `[*2:$]` `|->`/`|=>` counts are
  1/2 pass/fail, `[*3:$]` is 0/1, and `[+]` is 2/4. Fourteen focused drivers and
  all 270 current SVA-targeted drivers pass.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: extended SVA-045
  with direct finite consecutive range antecedents. `[*1:2]` publishes its two
  legal endpoint lengths independently and terminates at the upper bound. The
  old NFA produced three pass actions instead of two; controlled `|->` and
  `|=>` results are both 2/5 pass/fail. Sixteen focused drivers and all 270
  current SVA-targeted drivers pass.

- 2026-09-01, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded SVA-046
  and SVA-049 with direct finite goto/nonconsecutive implication antecedents.
  `[->1:2]` stops at the second occurrence; `[=1:2]` retains trailing false
  endpoints at count two and closes on the third occurrence. The old NFA pass
  counts were 5 and 2; the controlled per-start oracles both require 1.
  Eighteen focused drivers and all 270 SVA-targeted drivers pass.

- 2026-09-02, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded the
  SVA-064 through SVA-067 sampled-value coverage with standard explicit
  `clocking_event` syntax. The oracle distinguishes current context sampling
  from the strictly prior explicit-clock sample, including default history,
  simultaneous current/history edges, a gated event, a named clocking block,
  empty optional-clock inference, and procedural use. Exact explicit counts are
  rose/fell/stable/changed = 3/1/1/4; inferred counts are 2/1/2/3. Seven focused
  sampled-value/parser drivers and all 278 current SVA-targeted drivers pass.

- 2026-09-02, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened
  SVA-045 for a finite consecutive range used directly as a property. A
  sampled-history oracle observes 96 completed attempts: 31 succeed and 65
  exhaust. Nine successful attempts have two matching endpoints, yet the
  property pass action executes exactly 31 times rather than 40; the equivalent
  cover-sequence path continues to enumerate all matches. The Werror build and
  the focused repetition, empty-sequence, nested-range, property-composite,
  IEEE-core, and cover-sequence tests pass.

- 2026-09-02, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: the SVA-064
  through SVA-067 lowering first retained the four-state formulas structurally:
  `$stable` uses case equality and `$rose`/`$fell` use case inequality plus case
  equality. On 2026-09-03, hidden unknown masks upgraded this to an executable
  dynamic-X transition oracle for directly assigned packed module variables.
  Dynamic Z remains Open at the earlier `V3Tristate` pass boundary.

- 2026-09-03, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: upgraded
  SVA-072 from an unsupported compile-only shape to an executable `--fourstate`
  oracle. A validity pipeline advances with the same gate as `$past` and selects
  the IEEE 16.5.1 default sampled value until the requested depth exists. The
  test distinguishes an uninitialized `logic`, a declaration initializer that
  references another initialized variable, a two-state `bit`, a continuously
  driven net whose default is Z, and gated depth-two history. Eleven adjacent
  `$past`, sampled-value, and IEEE tests pass. X/Z preservation after a valid
  sample remains open for Z and storage outside the implemented hidden-mask
  subset; valid dynamically assigned X samples are now executable.

- 2026-09-02, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened
  SVA-041/SVA-042 with finite repetition of a fixed multi-cycle operand. The
  executable test distinguishes two overlapping antecedent outcomes, one
  first-success consequent outcome despite two legal endpoints, two direct
  property successes, three cover-sequence endpoints, and two independent
  property-local payload attempts. Endpoint expansion is bounded by a tested
  `--assert-unroll-limit` diagnostic; unbounded multi-cycle repetition remains
  an explicit Stage 2 gap. Fourteen adjacent regressions pass.

- 2026-09-02, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened
  SVA-087/SVA-088 and the 16.10 local-flow coverage with finite-window
  `within` match items. Three successful placements execute exactly three
  calls with direct/consequent payload sums 4 and 19; antecedent publication
  starts three consequences carrying values 11, 12, and 11. Separate negative
  cases reject a sibling operand read and blocked flow-out when both operands
  assign the same local. The Werror build and nine focused positive/negative,
  range, intersect, local-payload, and IEEE drivers pass.

- 2026-09-02, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened
  SVA-078/SVA-079 and the 16.10/16.11 payload coverage with fixed and finite
  ranged `intersect`. Direct and consequent consumers resolve once, the cover
  consumer publishes two common endpoints, and an antecedent publishes two
  independent payload continuations whose values sum to 18. Separate tests
  verify one-time operand evaluation, a successful item in a losing operand,
  local-flow diagnostics, expansion bounds, and clean unsupported handling of
  disjoint visible-side-effect topology.

- 2026-09-02, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened
  SVA-075 through SVA-077 and 16.10/16.11 coverage with finite match-item
  sequence-`and`. A one-by-two cover produces two endpoint matches with source
  calls 2/1; a two-by-two cover produces four matches while source calls remain
  2/2, proving operand evaluation is independent from endpoint pairing. Exact
  checks also cover first-success property consumption, two antecedent payload
  continuations, early peer failure, overlapping attempts, local-flow errors,
  unbounded topology, and the expansion limit.

- 2026-09-02, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: extended
  SVA-043 consecutive-repetition coverage to a fixed-linear
  multi-cycle operand under `[*2:$]`. Exact executable checks distinguish
  direct/consequent first-success from six antecedent/cover endpoints, verify
  six overlapping property-local payload snapshots, stop after a failed
  extension, preserve six nonoverlapped outcomes, and cancel suspended
  producers with asynchronous `disable iff`. A direct assertion and cover
  property with a finite-range operand each resolve exactly three starts via
  exact-minimum path expansion. The equivalent all-endpoint antecedent or cover
  sequence remains a clean Unsupported boundary without an internal error.

- 2026-09-03, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: promoted
  SVA-006 and SVA-020 from a compile-only Unsupported boundary to executable
  constant four-state behavior. The self-checking regression deliberately uses
  `--x-assign 1` and proves exact 1/0/X/Z immediate pass/fail counts,
  X-containing logical equality failure versus case equality success, constant
  `$isunknown`, unknown-antecedent vacuity, unknown-consequent failure, a
  zero-hit unknown cover item, and the rule that an unknown constant
  `disable iff` condition does not disable a failing concurrent attempt.
  Dynamic X assignments and valid sampled X values are now covered by the
  hidden-mask runtime subset. Dynamic Z and broader storage/expression forms
  remain open.

- 2026-09-03, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: extended the
  hidden-mask runtime subset to direct dynamic Z assignment on packed module
  variables. SVA-006/SVA-020 and SVA-064 through SVA-067 now distinguish X and
  Z in case equality and preserve both through sampled history. Exact dynamic
  truth, implication, cover, disable, unknown, stable, changed, rose, and fell
  counts pass, together with twelve adjacent four-state/tristate/property drivers.
  Compound Z-producing expressions and broader storage remain open.

- 2026-09-03, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: strengthened
  SVA-084 with the IEEE 16.9.8 rule that `first_match` retains every sequence
  match tied at the earliest endpoint. The executable oracle covers finite
  sequence `and`, equal-window `intersect`, and multiple legal `within`
  placements, checks distinct automatic payload values for each endpoint,
  proves that a later otherwise-successful `intersect` realization is
  suppressed, and starts three independent delayed implication continuations.
  The old lowering either diagnosed these parallel match-item forms as
  Unsupported or lost payload after a continuation escaped its producer frame.
  The Werror compiler build and ten adjacent first-match, parallel-sequence,
  local-flow, and range regressions pass.

- 2026-09-04, revision `a70be274f-dirty`, Darwin 24.3.0 arm64: extended the
  executable four-state system-function gate so `$onehot`, `$onehot0`, and
  `$countones` accept a side-effecting two-state subexpression when the derived
  unknown mask is pure. The oracle proves one source evaluation per function
  and exact known results for a mixed 1/0/X/Z vector. Side-effecting dynamic
  indices remain a generated Unsupported diagnostic because value and mask
  evaluation would otherwise duplicate the index call. All thirteen dedicated
  four-state drivers pass.
