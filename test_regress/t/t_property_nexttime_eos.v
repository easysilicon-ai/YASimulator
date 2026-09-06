// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// nexttime is weak at end-of-simulation; s_nexttime is strong and executes
// the assertion's failure action when its alignment tick does not exist.

module t (
    input clk
);

  int cyc = 0;

  assert property (@(posedge clk) (cyc == 2) |-> nexttime [5] 1'b0)
  else $display("WEAK_FAIL_BAD");

  assert property (@(posedge clk) (cyc == 2) |-> s_nexttime [5] 1'b0)
  else $display("STRONG_EOS_FAIL");

  // The default failure action must remain the standard assertion diagnostic.
  assert property (@(posedge clk) (cyc == 2) |-> s_nexttime [6] 1'b1);

  // A one-tick form uses a scalar pending state rather than the delay ring.
  assert property (@(posedge clk) (cyc == 4) |-> s_nexttime 1'b0)
  else $display("STRONG_ONE_EOS_FAIL");

  // Once the outer strong alignment tick exists, its strength does not leak
  // into a nested weak property's future obligation.
  assert property (@(posedge clk) (cyc == 2) |-> s_nexttime nexttime [5] 1'b0)
  else $display("NESTED_WEAK_FAIL_BAD");

  assert property (@(posedge clk) (cyc == 2) |-> nexttime s_nexttime [5] 1'b0)
  else $display("NESTED_STRONG_EOS_FAIL");

  // A strong cover obligation is not an assertion failure at end-of-simulation.
  cover property (@(posedge clk) (cyc == 2) |-> s_nexttime [5] 1'b1)
    $display("COVER_MATCH_BAD");

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 5) begin
      $display("*-* All Finished *-*");
      $finish;
    end
  end

endmodule
