<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# P11 known-value benchmark checkpoint

Date: 2026-09-06

These checkpoints compare the clean parent commit (B0), the current workspace with `--fourstate`
disabled (B1), enabled with all input B planes held at zero (B2), and enabled with deterministic X/Z
injection (B3). They cover a datapath/memory workload and a multi-driver workload rather than the
complete P11 matrix.

## Environment and workload

- Host: Apple M2, macOS 15.3.1 (Darwin 24.3.0 arm64).
- Compiler: Apple clang 16.0.0 (clang-1600.0.26.6).
- B0 compiler: clean detached worktree at `a70be274f000ecb76fa7e8c61fa2e168c05c5866`.
- Verilator flags: `--cc --exe --build -j 8 -O3 -CFLAGS -O3`; B2 adds `--fourstate` and
  `-DVL_FOURSTATE_BENCH`.
- Workload: `t_sva_fourstate_perf`, a 257-bit four-stage arithmetic/logic pipeline with a
  64-entry by 257-bit fixed memory. A deterministic 4096-cycle stimulus table is generated before
  the timed simulation loop and then repeated, so random generation is not part of the measurement.
- Timed work: 40,000,000 complete clock cycles after reset. Each configuration ran seven times in
  alternating order. B1/B2 produced checksum `44953691`; B3 produced A/B checksum
  `00000000/00000000` at that cycle count. The B3 regression also locks the nonzero 1000-cycle
  checksum `fffffffe/fffffffe` and proves that both X and Z are injected and unknown bits reach the
  output.

## Results

### Dormant-path comparison

The B0/B1 pair executes identical generated-model semantics and produces the same 1000-cycle and
40-million-cycle checksums, `0f8d00a0` and `44953691`, respectively. Seven alternating measurements
gave these raw wall-time samples:

| Sample | B0 clean two-state | B1 current two-state |
|---:|---:|---:|
| 1 | 2.13 s | 2.12 s |
| 2 | 2.12 s | 2.11 s |
| 3 | 2.12 s | 2.12 s |
| 4 | 2.12 s | 2.11 s |
| 5 | 2.12 s | 2.11 s |
| 6 | 2.12 s | 2.11 s |
| 7 | 2.12 s | 2.11 s |

| Metric | B0 clean two-state | B1 current two-state | B1 / B0 |
|---|---:|---:|---:|
| Simulation wall-time median | 2.12 s | 2.11 s | 1.00x (-0.5%) |
| Simulation wall-time p10 / p90 | 2.12 / 2.13 s | 2.11 / 2.12 s | - |
| Runtime peak RSS median | 2,113,536 B | 2,162,688 B | 1.02x |
| Retired instructions, median | 45.539245 billion | 45.539295 billion | 1.000001x |
| Generated model C++/headers | 56,651 B | 56,451 B | 1.00x |
| Fresh build wall time, one sample | 3.18 s | 2.92 s | 0.92x |
| Fresh build peak RSS, one sample | 259,555,328 B | 283,852,800 B | 1.09x |
| Final executable | 319,720 B | 368,088 B | 1.15x |

B1 passes the plan's dormant-path gates: median runtime did not increase, while the one-shot build
RSS increase was 9.4%, below the 10% limit. The 48,368-byte executable-size increase is real for
this tiny statically linked model, but it is not execution overhead: retired instructions are equal
to measurement precision, and enabling four-state on the current tree adds only another 80 bytes.
The B0/B1 executable comparison includes all runtime/compiler changes in the workspace since the
parent commit, not only four-state support, so larger representative designs are still required to
separate fixed runtime-library size from generated-model growth.

### Enabled four-state comparison

| Metric | B1 two-state | B2 four-state, known inputs | B2 / B1 |
|---|---:|---:|---:|
| Simulation wall-time median | 2.11 s | 3.03 s | 1.44x |
| Simulation wall-time observed range | 2.11-2.12 s | 3.03-3.04 s | - |
| Throughput from median | 18.96 Mcycles/s | 13.20 Mcycles/s | 0.70x |
| Runtime peak RSS median | 2,162,688 B | 2,129,920 B | 0.98x |
| Generated model C++/headers | 56,451 B | 107,417 B | 1.90x |
| Final executable | 368,088 B | 368,168 B | 1.0002x |
| Fresh build wall time, one sample | 2.92 s | 2.66 s | 0.91x |
| Fresh build peak RSS, one sample | 283,852,800 B | 287,326,208 B | 1.01x |

The runtime RSS and one-shot build-time differences are below the noise floor of this small model.
The useful findings are that the A/B lowering nearly doubles generated model source for this
four-state-dense design, while shared runtime code dominates the final executable and keeps its
increase to 80 bytes. Known-value simulation is 1.44 times the two-state time, within the plan's
initial R2 target of at most 3 times for semantically comparable B2 workloads.

## X/Z-injected result

B3 uses the same generated four-state model as B2 and changes only the C++ input workload. Each
257-bit input contains deterministic known, X, and Z bits. The arithmetic pipeline rapidly spreads
unknown bits, so this is a propagation-heavy stress workload rather than a claim about typical X/Z
density in a user design.

| Metric | B2 known inputs | B3 X/Z inputs | B3 / B2 |
|---|---:|---:|---:|
| Simulation wall-time median | 3.03 s | 3.00 s | 0.99x |
| Simulation wall-time observed range | 3.03-3.04 s | 3.00-3.00 s | - |
| Throughput from median | 13.20 Mcycles/s | 13.33 Mcycles/s | 1.01x |
| Runtime peak RSS median | 2,129,920 B | 2,310,144 B | 1.08x |
| Final executable | 368,168 B | 368,168 B | 1.00x |
| Retired instructions, median | 64.180 billion | 64.061 billion | 1.00x |

The B3 stimulus table stores an additional B plane, accounting for approximately 144 KiB and the
observed RSS increase. X/Z mask generation occurs before the measured cycle loop. The generated
model has no separate interpreter or fallback path for unknown values; B2 and B3 execute essentially
the same number of instructions. Relative to B1, B3 is 1.42x, still below the initial 3x R2 budget
on this workload.

## Equal-strength multi-driver checkpoint

The second workload uses 8-, 32-, and 128-bit `tri` buses with 1, 2, 4, and 16 equal-strength
drivers. The known-value workload enables only driver zero; the X/Z workload varies all-off, one,
two, sixteen, and pseudo-random driver-enable masks. Performance runs execute 25,000,000
evaluations with the independent reference removed from the timed loop.

The normal 1000-cycle regression retains an independent per-bit resolver oracle. It ignores Z when
another value drives the bit, returns Z if all enabled contributions are Z, and returns X for an X
driver or a 0/1 conflict. The old statement-temporary lowering failed this oracle. The accepted pure
two-state-condition expression path passes it with known checksum `ad6315e8` and X/Z A/B checksum
`cad35ec3/014cc250`.

| Metric | B0 clean | B1 current | B2 four-state known | B3 four-state X/Z |
|---|---:|---:|---:|---:|
| Wall-time median | 1.69 s | 1.69 s | 5.00 s | 6.14 s |
| Observed wall-time range | 1.69-1.70 s | 1.69-1.71 s | 5.00-5.69 s | 6.13-6.42 s |
| Runtime peak RSS median | 3,014,656 B | 3,063,808 B | 4,145,152 B | 4,145,152 B |
| Retired instructions, median | 33.371 billion | 33.373 billion | 96.175 billion | 103.920 billion |
| Generated model C++/headers | 66,841 B | 66,841 B | 507,689 B | 507,689 B |
| Final executable | 318,856 B | 367,192 B | 384,248 B | 384,248 B |

B1/B0 wall time is 1.00x. B2/B0 is 2.96x and its runtime RSS is 1.38x, so this deliberately dense
multi-driver case narrowly satisfies the initial R2 limits. B3/B2 is 1.23x; B3 is not
semantically comparable with B0. Four-state lowering expands the generated source to 7.59x B1,
but the final executable is only 1.046x B1 because shared runtime code dominates this small model.

This workload also exposed a lifetime error: four-state temporaries from separate continuous
assignments were returned to a reuse pool even though all continuous assignments remain live
concurrently. The fix retains reuse for sequential procedural statements but gives continuous
assignments distinct temporaries. The 64-combination three-driver regression and the independent
bus oracle pass after the change.

### Dormant build-cost gate

Repeated cold builds initially showed a real regression despite unchanged generated B1 model code:
B0 medians were 2.11 s and 256,049,152 B, while B1 was 2.50 s and 289,816,576 B (+18.5% and
+13.2%). Isolated compilation showed that the cost was in `verilated.cpp`, where assertion
registry, process, binary-attempt, and VPI callback runtime had been compiled for every model even
when the design generated no assertion state.

The runtime is now selected by actual generated `VlAssertionState` use through `VM_ASSERT`, not by
the default value of the `--assert` option. Legacy global assertion controls remain available in the
lightweight path. Models with assertion state retain the complete runtime. GNU Make and CMake each
have positive and negative selection tests.

After this gate, three fresh valid B1 builds measured 2.48/2.22/2.21 s and
258,965,504/269,352,960/264,421,376 B. The medians are 2.22 s and 264,421,376 B: +5.2% wall time
and +3.3% RSS relative to B0, both below the 10% budget. Isolated `verilated.cpp` compilation has a
1.64 s and 255,754,240 B median, compared with the earlier ungated 1.88 s and 290,947,072 B sample.

## Fixed-memory access checkpoint

The third workload uses synchronous writes and combinational dynamic-index reads across fixed
unpacked memories of 16x8, 256x32, 1024x65, and 4096x257 bits. The normal 1000-cycle regressions
retain independent A- and B-plane memory mirrors and check every read. They pass in B1, B2, and B3;
B1 and B2 produce the same A checksum `da83e5d1`, while the X/Z-injected B3 workload produces
`9e1cb276/d0575f51` and proves that both X and Z reach an output.

The first B2 build exposed a post-widthing AST bug rather than a benchmark issue. V3Fourstate made
array/select bounds checks with a 32-bit limit and a narrow index, then handed the mismatched
comparison directly to DFG. Bounds checks now explicitly normalize both operands to a common
unsigned width. The fixed-memory regressions and the adjacent dynamic-select, unpacked-array,
wildcard, case, and wide-value four-state regressions pass after the fix.

Performance runs execute 40,000,000 cycles with the reference mirror removed from the timed loop.
Seven runs used alternating B0/B1/B2/B3 and B3/B2/B1/B0 order. Every B0/B1/B2 run produced A
checksum `69331cbe`; every B3 run produced `dbf25c8c/6c88718a`.

| Metric | B0 clean | B1 current | B2 four-state known | B3 four-state X/Z |
|---|---:|---:|---:|---:|
| Wall-time median | 2.07 s | 2.08 s | 2.86 s | 2.84 s |
| Observed wall-time range | 2.07-2.09 s | 2.07-2.09 s | 2.86-2.87 s | 2.84-2.87 s |
| Runtime peak RSS median | 2,424,832 B | 2,441,216 B | 2,850,816 B | 2,899,968 B |
| Retired instructions, median | 43.204 billion | 43.204 billion | 60.708 billion | 60.789 billion |
| Generated model C++/headers | 50,427 B | 50,427 B | 64,933 B | 64,933 B |
| Final executable | 320,512 B | 338,320 B | 338,576 B | 338,576 B |

B1/B0 wall time is 1.00x and its retired instruction count is unchanged. B2/B1 wall time is 1.38x,
runtime RSS is 1.17x, generated model source is 1.29x, and the final executable grows by 256 bytes.
B3/B2 is 0.99x. This memory-heavy sample is inside the R2 limits and materially less expensive than
the deliberately dense equal-strength multi-driver workload.

## Event-network checkpoint

The fourth workload contains 64 independent scalar `posedge`, `negedge`, and change-sensitive
processes, eight derived-clock counters, nonblocking updates, and a low-active asynchronous reset
pulse every 257 cycles. The normal B1/B2/B3 regressions use the explicit 16-entry IEEE edge table
as an independent C++ reference, compare every event parity and derived counter, and require the B3
stimulus to cover all 16 old/new state pairs. The 1000-cycle known and X/Z checksums are
`d9f8b506` and `51017b25`; all three configurations pass.

Performance runs execute 3,000,000 cycles with per-cycle reference checks removed. Seven runs use
alternating configuration order. Every B0/B1/B2 run produced checksum `bd517057`; every B3 run
produced `2aec5afd`.

| Metric | B0 clean | B1 current | B2 four-state known | B3 four-state X/Z |
|---|---:|---:|---:|---:|
| Wall-time median | 1.97 s | 1.97 s | 2.67 s | 2.89 s |
| Observed wall-time range | 1.93-1.99 s | 1.93-1.98 s | 2.62-2.69 s | 2.85-2.92 s |
| Runtime peak RSS median | 1,982,464 B | 1,982,464 B | 2,048,000 B | 2,048,000 B |
| Retired instructions, median | 30.564 billion | 30.564 billion | 45.421 billion | 45.960 billion |
| Generated model C++/headers | 415,856 B | 415,856 B | 816,255 B | 816,255 B |
| Final executable | 353,400 B | 354,632 B | 354,600 B | 354,600 B |

B1/B0 is 1.00x in both time and retired instructions. B2/B1 time is 1.36x, runtime RSS is 1.03x,
and retired instructions are 1.49x. Generated source is 1.96x, while the final executable is
effectively unchanged. B3/B2 is 1.08x because X/Z transitions exercise more edge predicates. The
workload remains inside the R2 performance limits.

## Remaining P11 work

- Add controlled X/Z-density variants if later profiling needs to separate sparse from
  propagation-heavy behavior.
- Measure at least three representative designs without changing their source semantics.
- Run the complete focused four-state and relevant two-state regressions, followed by the full
  regression only after those groups pass.
