// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  bit late_change = 0;
  int cyc = 0;

  initial forever #1 clk = ~clk;

  // Match at offset three, inside [2:4].
  assert property (@(negedge clk) (cyc == 1) |-> s_eventually [2:4] (cyc == 4))
    $display("STRONG_RANGE_PASS");
  else $display("STRONG_RANGE_PASS_BAD");

  // Fixed-delay linear sequences are evaluated at every possible endpoint;
  // overlapping candidate starts must not be serialized or dropped.
  assert property (@(negedge clk) (cyc == 1) |-> s_eventually ##1 (cyc == 3))
    $display("PREFIX_DELAY_PASS");
  else $display("PREFIX_DELAY_PASS_BAD");
  assert property (@(negedge clk) (cyc == 1) |->
                   s_eventually [1:3] ((cyc == 3) ##1 (cyc == 4)))
    if (cyc == 4) $display("LINEAR_DELAY_PASS");
  else $display("LINEAR_DELAY_PASS_BAD");

  // A ranged sequence body has a separate legal start window for every
  // realization.  The second property would match if the one-cycle path were
  // incorrectly allowed to start one tick outside eventually[0:0].
  assert property (@(negedge clk) (cyc == 1) |->
                   s_eventually [0:0] ((cyc == 1) ##[1:2] (cyc == 3)))
    $display("INNER_RANGE_PASS");
  else $display("INNER_RANGE_PASS_BAD");
  assert property (@(negedge clk) (cyc == 1) |->
                   s_eventually [0:0] ((cyc == 2) ##[1:2] (cyc == 3)))
    $display("INNER_RANGE_WINDOW_FAIL_BAD");
  else $display("INNER_RANGE_WINDOW_FAIL");

  // Sequence-or branches retain their individual durations.  A property
  // consumes the first successful endpoint, while starts outside the eventual
  // window must not become candidates at later endpoint samples.
  assert property (@(negedge clk) (cyc == 1) |->
                   s_eventually [0:0] (((cyc == 1) ##1 (cyc == 2)) or
                                       ((cyc == 1) ##2 (cyc == 3))))
    $display("INNER_OR_PASS");
  else $display("INNER_OR_PASS_BAD");
  assert property (@(negedge clk) (cyc == 1) |->
                   s_eventually [0:0] (((cyc == 2) ##1 (cyc == 3)) or
                                       ((cyc == 2) ##2 (cyc == 4))))
    $display("INNER_OR_WINDOW_FAIL_BAD");
  else $display("INNER_OR_WINDOW_FAIL");

  // Finite consecutive repetition expands to independent endpoint durations.
  assert property (@(negedge clk) (cyc == 1) |->
                   s_eventually [0:0] ((cyc == 1 || cyc == 2)[*2]))
    $display("INNER_REPEAT_PASS");
  else $display("INNER_REPEAT_PASS_BAD");

  // A completed finite window fails for both strong and weak eventually.
  assert property (@(negedge clk) (cyc == 1) |-> s_eventually [2:3] (cyc == 5))
    $display("STRONG_RANGE_FAIL_BAD");
  else $display("STRONG_RANGE_FAIL");
  assert property (@(negedge clk) (cyc == 1) |-> eventually [2:3] (cyc == 5))
    $display("WEAK_RANGE_FAIL_BAD");
  else $display("WEAK_RANGE_FAIL");

  // Simulation ends before the lower bound. Strong eventually fails, while
  // weak eventually succeeds because its finite window is incomplete.
  assert property (@(negedge clk) (cyc == 6) |-> s_eventually [2:4] 1'b0)
    $display("STRONG_EOS_FAIL_BAD");
  else $display("STRONG_EOS_FAIL");
  assert property (@(negedge clk) (cyc == 6) |-> eventually [2:4] 1'b0)
    $display("WEAK_EOS_PASS");
  else $display("WEAK_EOS_PASS_BAD");

  // A value change after the final assertion clock is not an SVA endpoint.
  assert property (@(negedge clk) (cyc == 6) |-> s_eventually late_change)
    $display("STRONG_LATE_CHANGE_BAD");
  else $display("STRONG_LATE_CHANGE_FAIL");
  assert property (@(negedge clk) (cyc == 6) |-> eventually [0:$] late_change)
    $display("WEAK_LATE_CHANGE_PASS");
  else $display("WEAK_LATE_CHANGE_BAD");

  always @(posedge clk) begin
    ++cyc;
    if (cyc == 7) begin
      late_change = 1;
      $display("*-* All Finished *-*");
      $finish;
    end
  end
endmodule
