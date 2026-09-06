<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Project-level SVA and coverage inventory

Scan date: 2026-09-01

This report inventories the already-downloaded projects that can be used as
post-implementation acceptance tests for Verilator's SVA work.  The project
trees were scanned read-only; no project source was changed.

## Counting rules

- "Concurrent directives" counts active source lines beginning with an
  optional label and `assert property`, `assume property`, `cover property`, or
  `restrict property`.  Commented-out examples are excluded.
- "Property declarations" and "sequence declarations" count active declaration
  lines.  A declaration and the directive that instantiates it are counted
  separately in their respective columns, not as two assertions.
- Functional coverage (`covergroup`, `coverpoint`, and `cross`) is reported
  separately.  It is not SVA `cover property`, and a functional-coverage
  failure should not be reported as an SVA semantic failure.
- OpenTitan uses assertion macros.  Its direct UART macro invocations and the
  SVA in the bound TL-UL checker are therefore itemized instead of forcing them
  into the same raw-source count.

## Summary

| Project | Concurrent directives | Declarations | Functional coverage | Main SVA value |
|---|---:|---:|---:|---|
| Fastfwd | 1 assert | 0 property, 0 sequence | none | Simple generated concurrent assertion in real RTL |
| AXI4 AVIP | 30 asserts | 30 properties | 2 covergroups, 24 coverpoints | `$stable`, `$isunknown`, `$rose`, `|->`, `|=>`, `s_until_with`, bind-to-BFM |
| Pulpino SPI | 3 asserts | 3 properties | 12 covergroups, 37 labelled coverpoints | Simple next-cycle assertions plus a large coverage workload |
| I3C AVIP | 0 | 0 | 2 covergroups, 14 labelled coverpoints | No SVA; useful only as UVM/functional-coverage compatibility regression |
| AXI Matrix Accelerator | 56 asserts | 23 properties | 8 covergroups, 17 labelled coverpoints, 3 crosses | `$past`, `$rose`, `$fell`, `$stable` on aggregates, reset disabling, many inline assertions |
| OpenTitan UART, direct | 22 assertion-macro invocations | Macro-expanded | 11 covergroups, 19 labelled coverpoints, 5 crosses | Macro preprocessing, bind, four-state reset guards, `$onehot0`, pulse checks |
| OpenTitan UART's bound `tlul_assert` | 17 asserts, 9 assumes, 10 device-side covers after macro expansion | 31 explicit sequences plus macro-generated sequences | separate from covergroups | Named sequence composition, local sequence variables, match-item assignment, `##0`, `##1`, `[->1]`, assert/assume/cover |

The first five projects contain 90 source-level concurrent assertions in total.
The OpenTitan count is intentionally separate because macros and generate
branches make a raw textual total misleading.

## 1. Fastfwd

Path: `../fastfwd`

### Inventory

- SVA file: `design/ff_issq.v`
- One source assertion inside nested generate loops:

  ```systemverilog
  @(posedge clk) disable iff (rst_n != 1)
  issq_wr_en[u][y] |-> ~issq_vld[u][y]
  ```

- `LANE_WIDTH` is 4 and `ISSQ_BNK_DEP` is 12, so the single source assertion
  elaborates into 48 assertion instances.
- No `property`, `sequence`, `assume property`, `cover property`, or functional
  covergroup was found.

### What it tests and risks

- Tests labelled concurrent assertions in generate scopes, elaborated assertion
  multiplicity, overlapping implication, and `disable iff`.
- It is a low-risk SVA case, but a useful first end-to-end check because the
  assertion is embedded in a sizeable RTL/UVM project.
- Reset is disabled with `rst_n != 1`, which deliberately treats X as disabled
  under four-state simulation.  Verilator's two-state execution cannot by
  itself validate all X behavior; compare an X-injected micro-test separately.

### Existing integration

- File list: `verification/cfg/tb.f`, which includes `design/rtl_sim.f` and
  therefore `design/ff_issq.v`.
- UVM top: `verification/harness.sv`; UVM test class: `base_test`.
- Cases are selected with `+tc=tc001` and `+tc=tc0f1`.
- Existing built model: `verification/sim/obj_vlt_fastfwd/Vharness`.
- Existing result logs show both `tc001` and `tc0f1` passing with zero UVM
  errors/fatals.  The SVA acceptance rerun must additionally search the log for
  `%Error`/assertion failures rather than relying only on the UVM summary.

## 2. AXI4 AVIP

Path: `../axi4_avip`

### Inventory

- `src/hdl_top/master_assertions.sv`: 15 properties and 15 asserts.
- `src/hdl_top/slave_assertions.sv`: 15 properties and 15 asserts.
- The two files cover five AXI channels.  For every channel they check:
  signal stability during backpressure, absence of unknown payload values when
  valid, and valid remaining asserted through handshake.
- Main constructs: explicit clocks, `disable iff`, `|->`, `|=>`, `$stable`,
  `$isunknown`, `$rose`, and strong `s_until_with`.
- The assertion interfaces are bound to the master/slave monitor BFMs.  Both
  assertion files are present in `sim/axi4_compile.f`.
- Functional coverage is in
  `src/hvl_top/master/axi4_master_coverage.sv` and
  `src/hvl_top/slave/axi4_slave_coverage.sv`: 2 covergroups and 24 labelled
  coverpoints in total.

### What it tests and risks

- This is the best existing project test for strong-until termination and
  practical AXI backpressure behavior.
- The source comments say "until ready is low" in some stability checks, while
  the property expression checks the ordinary valid/ready stall condition.  Use
  the expression, not the prose comment, as the cross-simulator oracle.
- Functional coverage has independent open gaps: explicit cross-bin selection
  with `binsof`, `intersect`, and `&&` currently emits `COVERIGN`.  Those gaps
  must not be confused with the 30 SVA assertions passing.
- `$isunknown` results on a two-state model are not a complete four-state
  equivalence test.  Compile/execute correctness is still valuable, but an
  X/Z-directed standard test is required for semantic sign-off.

### Existing integration

- Work directory: `../axi4_avip/sim/questasim`.
- Project-provided commercial-simulator flow:

  ```sh
  make compile MODE=b2b
  make simulate test=axi4_back_to_back_write_read_test uvm_verbosity=UVM_NONE
  make regression testlist_name=axi4_back_to_back_regression.list MODE=b2b
  ```

- The local Verilator build uses `sim/verilator_wrap.sv`, the same shared
  `sim/axi4_compile.f`, and the flattened UVM 1.2 NO-DPI source used by the
  existing UVM compatibility flow.
- Required acceptance case: `axi4_back_to_back_write_read_test`, 130 total
  transactions with 65 reads and 65 writes, zero UVM errors/fatals, no assertion
  failure, and simulation wall time below 270 seconds.
- Then run the three shipped lists/modes:
  `axi4_back_to_back_regression.list`,
  `axi4_standalone_master_regression.list`, and
  `axi4_standalone_slave_regression.list`.

## 3. Pulpino SPI Master IP Verification

Path: `../pulpino__spi_master__ip_verification`

### Inventory

- SVA file: `src/dv/hdl_top/assertions/fifo_assertions.sv`.
- Three properties and three asserts:
  software clear empties the FIFO on the next clock, dequeue-only changes the
  element count, and enqueue-only changes the element count.
- Main constructs: named properties, explicit clock, `|=>`, and `$stable`.
- The assertion interface is bound to `spi_master_fifo` in
  `src/dv/hdl_top/hdl_top.sv` and is included by `sim/verif_compile.f`.
- Functional coverage: 12 active covergroups and 37 labelled coverpoints.
  Two hand-written agent covergroups are supplemented by ten generated
  SystemRDL/UVM register coverage groups.

### What it tests and risks

- The SVA is intentionally simple and is a good next-cycle sampling check.
- The properties have no `disable iff`; they rely on antecedent values during
  reset.  This should be retained for project fidelity but accompanied by a
  focused reset-start test in the standard-derived suite.
- The project has an invalid enum coverage bin (`PSEL_CP` includes numeric zero
  although zero is not an enum member).  Both VCS and the fixed local Verilator
  correctly reject it.  This is a project-source problem, not an SVA failure.
- Other functional coverage gaps are documented in the project's
  `verilator_bugs.md`: explicit cross-bin selection is unsupported and
  `option.comment` is ignored.
- The random long-transfer test is excluded from normal regression because an
  unconstrained 16-bit length can create an impractically long transaction.

### Existing integration

- Work directory: `../pulpino__spi_master__ip_verification/sim/questa_sim`.
- Project-provided flow:

  ```sh
  make compile
  make simulate test=pulpino_spi_master_ip_basic_write_read_reg_test \
      uvm_verbosity=UVM_NONE
  make regression \
      testlist_name=pulpino_spi_master_ip_verification_regression.list
  ```

- A clean project-level run is presently blocked before SVA execution by the
  invalid enum bin.  For Verilator acceptance, keep an as-shipped compile that
  must reject the bin, then use a temporary out-of-tree compatibility copy or a
  project-upstream fix to run the FIFO assertions.  Do not weaken Verilator's
  enum check and do not edit the downloaded project in place.

## 4. I3C AVIP

Path: `../i3c_avip`

### Inventory

- No active `assert property`, `assume property`, `cover property`, `property`,
  `sequence`, or `checker` was found.
- Functional coverage only: two covergroups and 14 labelled coverpoints in
  `src/hvl_top/controller/i3c_controller_coverage.sv` and
  `src/hvl_top/target/i3c_target_coverage.sv`.

### What it tests and risks

- This project cannot validate SVA temporal semantics.  It remains valuable as
  a UVM 1.2 and functional-coverage non-regression after compiler assertion
  changes.
- `option.comment` currently emits `COVERIGN`; comments in coverage metadata
  should not gate SVA sign-off.
- Existing local results show directed 32-bit write, read, and write-followed-
  by-read tests passing.  The random test has a project scoreboard mismatch, so
  it is not a clean Verilator SVA oracle.

### Existing integration

- Work directory: `../i3c_avip/sim/questa_sim`.
- Project-provided flow:

  ```sh
  make compile
  make simulate test=i3c_writeOperationWith32bitsData_test uvm_verbosity=UVM_NONE
  make simulate test=i3c_readOperationWith32bitsData_test uvm_verbosity=UVM_NONE
  make simulate test=i3c_WriteFollowedByReadOperationWith32bitsData_test \
      uvm_verbosity=UVM_NONE
  make regression testlist_name=i3c_standard_mode_regression.list
  ```

- For the SVA campaign, run the three directed tests as a non-regression gate;
  track the random scoreboard failure separately.

## 5. AXI Matrix Accelerator

Path: `../axi-matrix-accelerator`

### Inventory

The 56 active concurrent assertions are distributed as follows:

| File | Assert directives |
|---|---:|
| `rtl/axi/axi_lite_ctrl_wrapper.sv` | 5 |
| `rtl/controller/compute_wrapper.sv` | 25 |
| `rtl/mac/matmul_2x2_k2.sv` | 5 |
| `rtl/mac/matmul_2x2_kN.sv` | 6 |
| `rtl/mac/matmul_ctrlpath.sv` | 5 |
| `rtl/mac/matmul_datapath.sv` | 1 |
| `rtl/mac/matmul_mxn_kN.sv` | 6 |
| `rtl/mac/matmul_top.sv` | 3 |

There are 23 named property declarations; the remaining directives use inline
property expressions.  Constructs include `|->`, `|=>`, `$past`, `$rose`,
`$fell`, `$stable`, `$isunknown`, `disable iff`, `inside`, array expressions,
and fatal action blocks.  Functional coverage has 8 active covergroups, 17
labelled coverpoints, and 3 crosses.

### What it tests and risks

- This is the broadest medium-sized project-level assertion workload and the
  best check for sampled-value functions on arrays.  It previously exposed and
  now regresses Verilator's `$stable` handling for multidimensional unpacked
  arrays.
- Several `$past` uses have no past-valid/reset guard.  At time zero or the
  first sampled edge this can be a project assertion-quality problem rather
  than a simulator defect; compare any failure with VCS and with a minimal
  IEEE-derived test before changing Verilator.
- The project has many independent RTL/testbench defects, documented in its
  `verilator_bugs.md`.  Several full UVM tops are therefore conditional or hang.
  Project bugs must not be patched into Verilator and must not be silently
  treated as SVA pass results.
- Some assertion expressions are vacuous by construction, notably a valid/
  ready check containing `|| 1'b1`.  Successful execution is a compiler test,
  not evidence that the property is useful.

### Existing integration

- File lists: `scripts/filelist.f` for directed tops and
  `scripts/uvm_tb_filelist.f` for UVM.
- The shipped XSim UVM entry point is:

  ```sh
  ./scripts/run_xsim_uvm.sh all
  ```

  It assumes WSL and invokes Windows `xvlog`, `xelab`, and `xsim`; for Verilator,
  consume the same file list with the local UVM 1.2 NO-DPI wrapper.
- Assertion-enabled clean gates already identified in `verilator_bugs.md`:
  `matmul_2x2_k2_tb` and the smaller MAC/controller directed tops.  Also lint
  `cov_matmul` with `--timing --coverage`.
- Full as-shipped UVM compilation is currently blocked by project declaration
  ordering, signedness, reset synchronization, and stimulus defects.  Preserve
  both the clean directed pass set and an expected-failure ledger.

## 6. OpenTitan UART and TL-UL checker

Path: `../opentitan`

### Inventory

UART direct assertion macro invocations:

- `hw/ip/uart/rtl/uart.sv`: output-known checks, TX enable, alert/security
  checks.
- `hw/ip/uart/rtl/uart_core.sv`: two elaboration/static FIFO-depth assertions.
- `hw/ip/uart/rtl/uart_reg_top.sv`: two pulse assertions, one next-cycle
  response assertion, and one `$onehot0` address-decode assertion.
- `hw/ip/uart/dv/tb/tb.sv`: one testbench-level concurrent assertion.
- Total: 21 RTL macro invocations plus one TB invocation.

The bind file `hw/ip/uart/dv/sva/uart_bind.sv` binds both the generated UART CSR
checker and `hw/ip/tlul/rtl/tlul_assert.sv` to the DUT.  For the UART's Device
endpoint, `tlul_assert` contributes:

- 17 explicit assert directives and 9 formal-only assume directives in source;
- 31 explicit sequence declarations;
- 10 device-side `cover property` instances after `TLUL_COVER` and content-
  change macro expansion;
- simple and composed named sequences, sequence `and`, `$countones`,
  `$isunknown`, `inside`, `##0`, `##1`, `$changed`, local sequence variables,
  match-item assignments, and goto repetition `[->1]`.

UART functional coverage is separate:

- `hw/ip/uart/dv/env/uart_env_cov.sv`: 9 covergroups, 12 labelled coverpoints,
  3 crosses;
- `hw/dv/sv/uart_agent/uart_agent_cov.sv`: 2 covergroups, 7 labelled
  coverpoints, 2 crosses.

### What it tests and risks

- This is the highest-value Stage 2/3 project test because the bound protocol
  checker exercises per-attempt local payload (`pre_addr`/`pre_source`),
  match-item assignment, goto repetition, named sequence composition, cover
  directives, and assume directives in one real protocol environment.
- OpenTitan's standard assertion macros use four-state reset guards such as
  `disable iff ((__rst) !== '0)`.  A normal Verilator two-state simulation
  cannot be the sole oracle for X/Z behavior.
- The CSR assertion module is generated from `hw/ip/uart/data/uart.hjson`; the
  generated output and all FuseSoC dependencies must be included.  Compiling
  only `uart_bind.sv` is not a meaningful test.
- `assume property` has formal semantics that differ from simulation.  Check
  compilation in simulation, but use the formal target or focused standard
  tests to validate assumptions as constraints.

### Existing integration

- A normal OpenTitan Verilator preprocessing flow does not exercise these
  assertions: `prim_assert.sv` selects dummy macros under `VERILATOR`, and
  `tlul_assert.sv` separately excludes its checker body under the same define.
  Passing a normal UART Verilator build is therefore not assertion evidence.
  The 2026-09-03 source gate explicitly used `-UVERILATOR`, left the OpenTitan
  worktree unchanged, and confirmed after preprocessing that 23 asserts,
  9 assumes, 18 covers, and 41 named sequences were present. Both Device and
  Host parameterizations then passed `--lint-only --timing --assert
  --coverage-user` against the actual `top_pkg`, `prim_mubi_pkg`,
  `prim_secded_pkg`, `tlul_pkg`, and `tlul_assert` sources.
- The standard dynamic test command (the checked-in config selects VCS) is:

  ```sh
  dvsim hw/ip/uart/dv/uart_sim_cfg.hjson -i uart_smoke --fixed-seed=1
  ```

  This checkout currently has neither the `dvsim` entry point nor `fusesoc`, so
  the complete UART UVM run remains an environment gate rather than a reported
  pass.

- `hw/ip/uart/dv/uart_sim.core` already depends on
  `lowrisc:dv:uart_sva`; its config includes `uart_bind` as an additional
  simulation top.  Therefore the correct Verilator integration point is the
  FuseSoC/DVSim-generated source set, not a hand-maintained list of UART RTL.
- OpenTitan's checked-in Verilator simulation configuration is currently aimed
  at top-level software simulation rather than this UART UVM config.  For the
  local UVM-capable Verilator, generate the UART source set through FuseSoC,
  retain `uart_bind` and the generated CSR assertions, then invoke the same UVM
  1.2 NO-DPI wrapper strategy used for the AVIP projects.
- First acceptance test: `uart_smoke` with assertions and cover directives
  enabled.  Follow with `uart_tx_rx`, `uart_fifo_full`, `uart_fifo_overflow`,
  `uart_fifo_reset`, `uart_rx_parity_err`, and `uart_loopback` before attempting
  the complete regression.

## Recommended acceptance order

1. **Fastfwd `tc001` and `tc0f1`** -- quickest real-project smoke test; verifies
   generated assertion instances and guards against a general simulation-speed
   regression.
2. **Pulpino FIFO assertion micro-integration** -- three simple next-cycle
   checks, using an out-of-tree compatibility build because the as-shipped enum
   coverage bin is correctly rejected.
3. **AXI Matrix assertion-enabled directed tops** -- broad sampled-value and
   aggregate coverage without depending on its broken full UVM flow.
4. **AXI4 AVIP directed channel tests, then the 130-transaction write/read
   test** -- stresses strong-until and must retain the under-270-second runtime
   gate.
5. **OpenTitan UART smoke with the bound TL-UL and generated CSR checkers** --
   the strongest project-level Stage 2/3 semantic gate; run after focused
   standard tests have localized failures.
6. **I3C directed tests** -- UVM and functional-coverage non-regression only;
   do not count them toward SVA feature coverage.
7. **Clean full project regressions** -- only after the focused sequence above,
   with known project defects and functional-coverage limitations recorded as
   expected failures rather than hidden source edits.

## Pass criteria for the SVA campaign

- No compile-time `UNSUPPORTED`, internal error, or silent assertion removal for
  an in-scope SVA construct.
- Positive tests exercise both pass and fail attempts; a run with no assertion
  firing is not sufficient evidence by itself.
- `cover property` hit counts are checked separately from functional
  covergroups.
- For every ambiguous time-zero, X/Z, end-of-simulation, or reset result,
  compare against a commercial simulator and reduce it to a standard-derived
  regression before changing the compiler.
- Every Verilator fix found by a project gets a minimized `test_regress/t/`
  reproducer.  The project remains an integration gate, not the only regression
  for the bug.
- AXI4 AVIP's 130-transaction write/read test remains below 270 seconds, and
  Fastfwd simulation remains fast even if verilation itself is comparatively
  slow.

## 2026-09-01 validation checkpoint

- Fastfwd was rebuilt with the current source-tree Verilator and `--assert`.
  `tc001` and `tc0f1` both reported `TEST CASE PASSED`, with zero `UVM_ERROR`
  and zero `UVM_FATAL`; the current clean build used out-of-tree compatibility
  copies for two nonstandard source constructs and took 54.19 s. Measured CPU
  times were 0.674 s and 0.419 s.
- AXI Matrix `matmul_2x2_k2_tb` rebuilt and completed at 105 ps in 0.37 s,
  producing `Acc = '{{'h13, 'h16}, '{'h2b, 'h32}}`. Its standalone coverage
  module also passed current-Verilator lint.
- AXI4 AVIP `axi4_back_to_back_write_read_test` completed 65 writes and 65 reads
  with 130/130 passing. The clean compile took 32.41 s; simulation took 246.24 s
  externally and 244.804 s in the Verilator report, below the 270 s gate.
- Pulpino's current source remains a negative project gate: Verilator rejects
  the integer value 0 in an enum-typed coverage bin at
  `apb_master_coverage.sv:26`, matching the commercial-simulator FCIRS finding.
- These are integration gates for the currently implemented Stage 2 subset;
  they do not substitute for the pending full OpenTitan checker and complete
  Verilator regression.
- The focused `t_sva_project_tlul_payload` regression now executes the two
  sequence-local payload forms extracted from OpenTitan `tlul_assert`: fixed
  `##1` capture/compare and capture followed by `[->1] ##0`. Both retain
  independent overlapping payloads and produce exactly one expected cover
  action. It also executes the macro-generated `##1 $changed` channel cover at
  the negedge-equivalent clock, proving one changed hit, one stable miss, and
  reset cancellation. Four generated pending-request final assertions produce
  exactly one indexed failure normally and none with OpenTitan's
  `+disable_assert_final_checks` plusarg. This closes those compiler-semantic
  prerequisites, but is not yet a full OpenTitan UART build; the repository
  tool flow and the surrounding four-state checker surface remain separate
  gates.

## 2026-09-01 sampled-disable follow-up project gate

- Fastfwd rebuilt with the current source-tree compiler and `--assert` in
  38.00 s. `tc001` completed in 1.74 s and `tc0f1` in 0.41 s; both reported
  `TEST CASE PASSED` with zero `UVM_ERROR` and zero `UVM_FATAL`.
- AXI Matrix rebuilt in 2.67 s. `matmul_2x2_k2_tb` produced the expected
  accumulator matrix and finished at 105 ps in 0.91 s; its coverage module
  also passed lint.
- These runs used `LC_ALL=C LANG=C`. An earlier apparent 0.00 s result was
  discarded because the unavailable `C.UTF-8` locale stopped Perl before
  compilation; it is not counted as validation evidence.

## 2026-09-03 sampled-history project revalidation

- Fastfwd rebuilt from the recorded source list with the current compiler and
  `--assert`. Generated C++ contains 48 distinct assertion-state instances.
  `tc001` and `tc0f1` reported `TEST CASE PASSED`, zero `UVM_ERROR`, and zero
  `UVM_FATAL`; wall times were 1.39 s and 0.43 s.
- AXI Matrix rebuilt in 2.77 s. `matmul_2x2_k2_tb` produced
  `Acc = '{{'h13, 'h16}, '{'h2b, 'h32}}`, finished at 105 ps in 0.38 s, and
  the standalone coverage module passed lint.
- The OpenTitan TL-UL extracted payload regression passed with both named
  sequence-local cover shapes enabled.
- AXI4 AVIP rebuilt in 26.62 s. The assertion-enabled
  `axi4_back_to_back_write_read_test` completed 65 writes and 65 reads with
  130/130 passing and no failures. External wall time was 237.16 s and the
  Verilator report recorded 95.02 s CPU, below the 270 s acceptance gate.
- These runs validate the current sampled-history change against representative
  project traffic. They do not close the full four-state or full OpenTitan UART
  gates.

## 2026-09-03 nonvacuous-metrics and performance revalidation

- A reusable runtime-loaded Assertion VPI metrics plugin now checks matched and
  active assertion-object counts, attempts, success/failure, vacuous,
  disabled, killed, and derived nonvacuous outcome totals. Its standalone
  regression requires one matched active object, one or more nonvacuous
  outcomes, and zero failures.
- Fastfwd was rebuilt in a fresh model directory with the current compiler,
  `--assert`, and `--vpi`, without editing project sources. All 48 generated
  `assert_issq_wren_no_ovlp` objects were active. `tc001` produced 1,612,848
  attempts, 72,925 nonvacuous successes, and zero failures; `tc0f1` produced
  1,030,416 attempts, 42,854 nonvacuous successes, and zero failures. Both
  reported `TEST CASE PASSED` with zero `UVM_ERROR` and zero `UVM_FATAL`.
- AXI4 AVIP was freshly rebuilt from the recorded source list in 26.29 s.
  `axi4_back_to_back_write_read_test` completed 65/65 writes, 65/65 reads, and
  130/130 total transactions with zero failures. There were no UVM errors,
  fatals, mismatch messages, or `observed_id` diagnostics. External wall time
  was 231.12 s and Verilator CPU time was 94.717 s, below the 270 s hard gate.
