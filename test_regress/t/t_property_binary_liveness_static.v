// DESCRIPTION: Verilator: Static property binary with eventually and until operands
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  timeunit 1ns;
  timeprecision 1ps;

  bit clk = 0;
  bit one = 1;
  bit zero = 0;
  int eventually_equal_passes = 0;
  int eventually_equal_failures = 0;
  int eventually_unequal_passes = 0;
  int eventually_unequal_failures = 0;
  int until_implies_passes = 0;
  int until_implies_failures = 0;
  int until_iff_passes = 0;
  int until_iff_failures = 0;

  initial forever #1 clk = ~clk;
  initial $assertvacuousoff;

  // These are ordinary module-level concurrent assertions, which is the dominant source form.
  // Five attempts complete on the next tick; the sixth remains pending until $assertkill.
  a_eventually_equal:
  assert property (@(posedge clk)
                   (s_eventually [1:2] one) iff (s_eventually [1:2] one)) begin
    eventually_equal_passes++;
    $display("STATIC_EVENTUALLY_EQUAL_PASS");
  end else begin
    eventually_equal_failures++;
    $display("STATIC_EVENTUALLY_EQUAL_FAIL_BAD");
  end

  // Each root waits until the second candidate tick before the right operand fails. Four of six
  // roots therefore publish an unequal outcome before the final two are killed.
  a_eventually_unequal:
  assert property (@(posedge clk)
                   (s_eventually [1:2] one) iff (s_eventually [1:2] zero))
  else begin
    eventually_unequal_failures++;
    $display("STATIC_EVENTUALLY_UNEQUAL_FAIL");
  end

  // Both until operands resolve on their start tick. These cases distinguish implication and
  // equivalence truth tables while exercising strong and weak until variants.
  a_until_implies:
  assert property (@(posedge clk) (one s_until one) implies (zero s_until zero))
  else begin
    until_implies_failures++;
    $display("STATIC_UNTIL_IMPLIES_FAIL");
  end

  a_until_iff:
  assert property (@(posedge clk) (zero until_with zero) iff (zero s_until_with zero)) begin
    until_iff_passes++;
    $display("STATIC_UNTIL_IFF_PASS");
  end else begin
    until_iff_failures++;
    $display("STATIC_UNTIL_IFF_FAIL_BAD");
  end

  initial begin
    repeat (6) @(negedge clk);
    $assertkill;
    #0.1;
    `checkd(eventually_equal_passes, 5);
    `checkd(eventually_equal_failures, 0);
    `checkd(eventually_unequal_passes, 0);
    `checkd(eventually_unequal_failures, 4);
    `checkd(until_implies_passes, 0);
    `checkd(until_implies_failures, 6);
    `checkd(until_iff_passes, 6);
    `checkd(until_iff_failures, 0);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
