// DESCRIPTION: Verilator: IEEE 1800 SVA immediate, deferred, and sampling tests
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

module t;
  bit clk = 0;
  int cyc = 0;
  bit nba_sig = 0;
  int seen[1:20];
  int order = 0;

  function void pass_sva_007;
    seen[7]++;
  endfunction

  function void fail_sva_007;
    $display("SVA-007 expected deferred failure");
    seen[7]++;
  endfunction

  function void pass_sva_008;
    seen[8]++;
  endfunction

  function void fail_sva_008;
    $display("SVA-008 expected final failure");
    seen[8]++;
  endfunction

  function void report_sva_013;
    seen[13]++;
  endfunction

  function bit call_sva_013;
    // SVA-013: A deferred assertion in one function has an independent report
    // queue for each process that calls the function.
    a_sva_013: assert #0 (1'b1) report_sva_013();
    else $error("SVA-013 deferred assertion failed");
    return 1'b1;
  endfunction

  initial forever #1 clk = ~clk;

  // SVA-011: A deferred immediate assertion is legal at module scope.
  a_sva_011: assert #0 (1'b1) $display("SVA-011 hit");
  else $error("SVA-011 module-scope deferred assertion failed");

  // SVA-014: NBA writes at this edge must not change the sampled value.
  a_sva_014: assert property (@(posedge clk) cyc == 1 |-> nba_sig == 1'b0)
    ;
  else $error("SVA-014 did not use the preponed sample");
  c_sva_014: cover property (@(posedge clk) cyc == 1 && nba_sig == 1'b0)
    seen[14]++;

  // SVA-015: Every expression in an attempt observes one stable snapshot.
  a_sva_015: assert property (@(posedge clk) cyc == 2 |-> nba_sig == 1'b1)
    ;
  else $error("SVA-015 sampled snapshot changed within the time slot");
  c_sva_015: cover property (@(posedge clk) cyc == 2 && nba_sig == 1'b1)
    seen[15]++;

  // SVA-016: Explicit assertion clock.
  a_sva_016: assert property (@(posedge clk) cyc == 3 |-> 1'b1)
    ;
  else $error("SVA-016 explicit-clock property failed");
  c_sva_016: cover property (@(posedge clk) cyc == 3) seen[16]++;

  default clocking cb @(posedge clk); endclocking

  // SVA-017: Default assertion clock resolution.
  a_sva_017: assert property (cyc == 4 |-> 1'b1)
    ;
  else $error("SVA-017 default-clock property failed");
  c_sva_017: cover property (cyc == 4) seen[17]++;

  // SVA-019: Integral Boolean conversion treats zero as false and nonzero as true.
  a_sva_019: assert property (cyc == 5 |-> 7'h40)
    ;
  else $error("SVA-019 nonzero integral expression was not true");
  c_sva_019: cover property (cyc == 5 && 7'h40) seen[19]++;

  always_ff @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 1) nba_sig <= 1'b1;
    if (cyc == 2) nba_sig <= 1'b0;
  end

  initial begin
    // SVA-001: Passing immediate assertion and pass action.
    a_sva_001: assert (1'b1) seen[1]++;
    else $error("SVA-001 true immediate assertion failed");

    // SVA-002: Failing immediate assertion and fail action.
    a_sva_002: assert (1'b0) $error("SVA-002 false assertion passed");
    else begin
      $display("SVA-002 expected immediate failure");
      seen[2]++;
    end

    // SVA-003: Immediate assume uses the same pass/fail action semantics in simulation.
    m_sva_003_pass: assume (1'b1) seen[3]++;
    else $error("SVA-003 true immediate assume failed");
    m_sva_003_fail: assume (1'b0) $error("SVA-003 false assume passed");
    else begin
      $display("SVA-003 expected immediate assume failure");
      seen[3]++;
    end

    // SVA-004: Immediate cover executes only its pass action.
    c_sva_004_hit: cover (1'b1) seen[4]++;
    c_sva_004_miss: cover (1'b0) $error("SVA-004 false cover executed");

    // SVA-005: Pass and fail action blocks retain procedural ordering.
    a_sva_005_pass: assert (order == 0) order = 1;
    else $error("SVA-005 pass action ordering failed");
    a_sva_005_fail: assert (1'b0) $error("SVA-005 false assertion passed");
    else begin
      `checkd(order, 1);
      order = 2;
      seen[5]++;
    end

    // SVA-007: Observed deferred pass and failure actions.
    a_sva_007_pass: assert #0 (1'b1) pass_sva_007();
    else $error("SVA-007 true deferred assertion failed");
    a_sva_007_fail: assert #0 (1'b0) $error("SVA-007 false deferred assertion passed");
    else fail_sva_007();

    // SVA-008: Final deferred pass and failure actions.
    a_sva_008_pass: assert final (1'b1) pass_sva_008();
    else $error("SVA-008 true final assertion failed");
    a_sva_008_fail: assert final (1'b0) $error("SVA-008 false final assertion passed");
    else fail_sva_008();

    #2;
    `checkd(seen[1], 1);
    `checkd(seen[2], 1);
    `checkd(seen[3], 2);
    `checkd(seen[4], 1);
    `checkd(seen[5], 1);
    `checkd(order, 2);
    `checkd(seen[7], 2);
    `checkd(seen[8], 2);
    `checkd(seen[13], 2);

    wait (cyc >= 8);
    @(negedge clk);
    `checkd(seen[14], 1);
    `checkd(seen[15], 1);
    `checkd(seen[16], 1);
    `checkd(seen[17], 1);
    `checkd(seen[19], 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end

  initial begin
    void'(call_sva_013());
  end

  initial void'(call_sva_013());

endmodule
