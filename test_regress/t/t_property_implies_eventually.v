// DESCRIPTION: Verilator: property implies with finite eventually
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
  bit clk = 0;
  int cyc = 0;
  int false_lhs_fail = 0;
  int match_fail = 0;
  int finite_fail = 0;
  int overlap_fail = 0;
  int disabled_fail = 0;
  int nonvacuous_pass = 0;
  int implies_cover = 0;
  int sequence_pass = 0;
  int sequence_cover = 0;

  always #1 clk = !clk;

  initial $assertvacuousoff;

  // A false Boolean left property determines a nonvacuous success immediately.
  // This fail-only subset has no pass/VPI observer, but the EOS check still
  // proves that no phantom strong right-property attempt was started.
  assert property (@(negedge clk)
                   (cyc == 100) implies s_eventually [1:2] (cyc == 100))
  else begin
    false_lhs_fail++;
    $display("FALSE_LHS_FAIL_BAD");
  end

  // A true left property starts the finite eventual search at the same tick.
  assert property (@(negedge clk)
                   (cyc == 1) implies s_eventually [1:2] (cyc == 3))
  else match_fail++;
  assert property (@(negedge clk)
                   (cyc == 1) implies s_eventually [1:2] (cyc == 4))
  else finite_fail++;

  // Adjacent starts remain distinct and each reports its own exhausted window.
  assert property (@(negedge clk)
                   ((cyc == 1) || (cyc == 2)) implies
                       s_eventually [1:2] (cyc == 5))
  else overlap_fail++;

  // disable iff cancels the active right-property attempt before it can fail.
  assert property (@(negedge clk) disable iff (cyc == 2)
                   (cyc == 1) implies s_eventually [1:2] 1'b0)
  else disabled_fail++;

  // Property implication's false-left success is nonvacuous. At cyc==2 it coincides with the
  // right-property success started at cyc==1, so both the pass action and cover action execute
  // twice even with vacuous actions disabled.
  assert property (@(negedge clk) disable iff (cyc < 1 || cyc > 2)
                   (cyc == 1) implies s_eventually [1:1] (cyc == 2))
    nonvacuous_pass++;
  else $error("property implies action classification failed");
  cover property (@(negedge clk) disable iff (cyc < 1 || cyc > 2)
                  (cyc == 1) implies s_eventually [1:1] (cyc == 2))
    implies_cover++;

  // The same outcome split applies to an ordinary fixed-linear sequence on the right. The
  // sequence started at cyc==3 and the false-left root attempt at cyc==4 both succeed there.
  assert property (@(negedge clk) disable iff (cyc < 3 || cyc > 4)
                   (cyc == 3) implies ((cyc == 3) ##1 (cyc == 4)))
    sequence_pass++;
  else $error("property implies sequence action classification failed");
  cover property (@(negedge clk) disable iff (cyc < 3 || cyc > 4)
                  (cyc == 3) implies ((cyc == 3) ##1 (cyc == 4)))
    sequence_cover++;

  // An unfinished strong right property fails at EOS; weak eventually does not.
  assert property (@(negedge clk)
                   (cyc == 6) implies s_eventually [2:4] 1'b0)
  else $display("IMPLIES_STRONG_EOS");
  assert property (@(negedge clk)
                   (cyc == 6) implies eventually [2:4] 1'b0)
  else $display("IMPLIES_WEAK_EOS_BAD");

  always @(posedge clk) begin
    cyc++;
    if (cyc == 7) begin
      `checkd(false_lhs_fail, 0);
      `checkd(match_fail, 0);
      `checkd(finite_fail, 1);
      `checkd(overlap_fail, 2);
      `checkd(disabled_fail, 0);
      `checkd(nonvacuous_pass, 2);
      `checkd(implies_cover, 2);
      `checkd(sequence_pass, 2);
      `checkd(sequence_cover, 2);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
