<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Fastfwd four-state hot-region profile

Status: profiling and measurement-only discovery completed; no emitted fast-path transform is yet
accepted by this document.

## Locked workload

Both models use the repository-local `fourstate/bench/fastfwd_p11_tb.sv` harness and the unchanged
sources under `../fastfwd/design`.  The workload runs two million cycles.  Both B1 (four-state
disabled) and B2 (four-state enabled with known stimulus) produce 2,856,675 outputs and checksum
`fde89ba3ef948b85`; B2 observes no unknown backpressure or output-valid bit.

The profile used the already generated `obj_fastfwd_long_b1` and `obj_fastfwd_long_b2` models.  It
did not rebuild either model or modify the external project.

## Generated-model expansion

| Measurement | B1 | B2 | B2 / B1 |
|---|---:|---:|---:|
| Hot generated C++ lines | 21,843 | 134,078 | 6.14x |
| Hot generated C++ bytes | 2,840,280 | 13,266,639 | 4.67x |
| Root-header variables | 1,263 | 8,314 | 6.58x |
| Root-header bytes | 207,643 | 893,712 | 4.30x |
| Executable bytes | about 667 KiB | about 3.2 MiB | about 4.8x |
| Assignment-like operators in hot C++ | 3,887 | 30,535 | 7.85x |

B2 contains 35,629 ordinary four-state temporary references and 5,058 driver-temporary references
inside its twelve NBA hot functions.  The expansion is therefore not the unavoidable two-plane
storage factor alone: the current lowering materializes a much larger statement graph and prevents
the generated model from retaining the compact shape of the original expressions.

## Sampling result

macOS `sample` collected 3,895 one-millisecond B2 samples while the model was running.  The twelve
generated NBA functions account for 3,648 samples (93.7%).

| Function | Samples | Total samples | Generated lines | Main source area |
|---|---:|---:|---:|---|
| `nba_comb__TOP__4` | 781 | 20.1% | 21,866 | mixed issue queue, ROB, and driver resolution |
| `nba_comb__TOP__0` | 670 | 17.2% | 20,180 | issue queue, ROB control, and ROB banks |
| `nba_sequent__TOP__4` | 349 | 9.0% | 11,275 | clocked/NBA state and driver commits |
| `nba_comb__TOP__1` | 335 | 8.6% | 16,043 | issue queue and ROB control |
| `nba_comb__TOP__3` | 315 | 8.1% | 12,106 | issue queue and ROB data paths |
| `nba_comb__TOP__6` | 290 | 7.4% | 9,938 | issue queue fixed-array/select network |
| `nba_sequent__TOP__1` | 263 | 6.8% | 6,455 | clocked/NBA state |
| `nba_sequent__TOP__2` | 210 | 5.4% | 9,720 | clocked/NBA state and assertion sampling |
| `nba_sequent__TOP__0` | 129 | 3.3% | 4,970 | clocked/NBA state |
| `nba_comb__TOP__2` | 126 | 3.2% | 8,509 | issue queue wakeup comparisons |
| `nba_sequent__TOP__3` | 96 | 2.5% | 2,237 | clocked/NBA state |
| `nba_comb__TOP__5` | 84 | 2.2% | 9,216 | issue queue fixed-array/select network |

The B2 sample divides roughly into 66% combinational generated functions and 27% sequential/NBA
generated functions.  Assertion-control runtime accounts for about 1.8%; a separately built
`--no-assert` model was only about 4% faster.  Scheduler and evaluation iteration counts are equal
between B1 and B2.  The remaining slowdown is therefore distributed generated A/B work, not extra
event-kernel iterations, one resolver, or assertion bookkeeping.

The two-second B1 sample gives the useful absolute contrast.  Its one combinational function was
about 21% of samples, its two sequential functions about 35%, and assertion-control runtime about
15%.  Assertion absolute time is similar in B1 and B2; the four-state combinational body grows from
roughly half a second to the dominant part of a 19--24 second run.

## Architectural conclusion

Keep the canonical A/B storage and the already tested complete slow path.  The evidence does not
justify reverting to a three-plane representation or placing a dynamic four-state object in every
RTL value.  It does justify a new experiment at a larger boundary than an individual DFG component
or scalar assignment.

The next candidate is a known-input fast alternative for a scheduler-owned combinational region:

- the slow branch remains the current A/B lowering;
- the fast branch evaluates the original expression DAG on A values and writes the matching B
  destinations to known zero;
- a balanced guard reads the exact external B inputs of the region, so B-only transitions schedule
  and select the slow branch;
- fixed unpacked arrays and constant packed/unpacked selections are first-class region objects, not
  conservatively mislabeled as unrelated multi-writers;
- multi-driver resolution, operations capable of creating X from known inputs, dynamic invalid
  selections, side effects, and timing stay on the slow path unless separately proven;
- sequential/NBA expansion is a later stage and must preserve complete RHS snapshots and A/B commit
  ordering.

This is not a benchmark special case: eligibility is expressed entirely in AST ownership, writer,
purity, selection, and value-domain terms.  The external Fastfwd sources remain untouched.

## Frozen discovery and prototype gates

Before emitting a fast body, a measurement-only analyzer must show all of the following:

1. Eligible combinational regions cover at least 30% of Fastfwd's measured lowered operations.
2. Fixed-array and selected-write ownership is determined per base object and constant element or
   slice; overlaps are rejected, not guessed.
3. Guard words do not exceed 20% of the estimated operations skipped on the known path.
4. No AST, generated C++, checksum, or diagnostic changes during discovery.

An emitted prototype is accepted only if focused four-state semantics remain green, the two-million
cycle checksum remains exact, seven alternating warm samples improve B2 by at least 20%, B2/B1 is
at most 5x, generated hot source is at most 1.5x the accepted B2 model, and build time/RSS are at
most 1.2x.  A missed gate means revert the prototype and retain only this evidence.

## Discovery result

The measurement-only compiler probe was run with `--lint-only --stats`, so it executed the real
front-end and four-state lowering but emitted no model C++ and changed no simulation behavior.  The
probe was then removed from the compiler source.

| Counter | Result |
|---|---:|
| Four-state continuous-assignment roots | 2,514 |
| Eligible roots | 2,510 |
| Source expression operations | 24,344 |
| Eligible source operations | 24,332 |
| Lowered A/B operations in these roots | 28,227 |
| Eligible lowered A/B operations | 28,203 |
| Per-root guard words before region deduplication | 6,350 |
| Per-module boundary guard words after exact-access deduplication | 2,608 |
| Shape rejections | 4 |
| Timing, impure, dynamic-select, or known-to-X rejections | 0 |

The earlier whole-design inventory counted 57,365 lowered four-state operations.  The newly
eligible continuous regions therefore cover about 49.2% of that work, above the frozen 30% gate.
Boundary guard words are about 9.2% of eligible lowered operations, below the frozen 20% gate.  The
large drop from 6,350 to 2,608 is important: a useful implementation must guard a region from its
external B-plane dependencies, not repeat a leaf-mask test at each of 2,510 assignments.

This is a discovery pass, not a correctness proof for emission.  Before Stage B, the implementation
must additionally reject combinational SCCs or conservatively retain their B dependencies, verify
that read/write access hashes represent the same constant array element or packed slice, and keep
multi-driver resolver roots outside the known fast body.  These requirements prevent the measured
coverage from being converted into an unsafe optimization by simply relaxing flags.
