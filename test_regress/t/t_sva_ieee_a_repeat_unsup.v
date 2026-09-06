// DESCRIPTION: Verilator: IEEE 1800 zero-lower-bound repetition tests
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

module t (
    input bit clk
);
  // SVA-044 is behavior-checked by t_property_empty_sequence.
  // SVA-047 is behavior-checked by t_assert_goto_rep_unbounded.
  int cyc = 0;
  wire a = (cyc == 3) || (cyc == 6);
  wire goto_done = (cyc == 0) || (cyc == 4) || (cyc == 7);
  wire noncons_done = (cyc == 0) || (cyc == 1);
  int goto_hits = 0;
  int noncons_hits = 0;
  int empty_zero_delay_hits = 0;
  int empty_one_delay_hits = 0;
  int exact_goto_hits = 0;
  int exact_noncons_hits = 0;
  int unbounded_zero_hits = 0;

  // SVA-051: The empty match and both positive-count endpoints match the suffix.
  c_sva051: cover property (@(posedge clk)
                            (cyc == 0) |-> a[->0:2] ##1 goto_done)
      goto_hits++;

  // SVA-052: Besides the empty match, the zero-count case may extend through a positive run
  // of !a before the first occurrence. This stimulus makes exactly those two endpoints match.
  c_sva052: cover property (@(posedge clk)
                            (cyc == 0) |-> a[=0:2] ##1 noncons_done)
      noncons_hits++;

  // A zero-delay concatenation after an empty match never matches; a one-delay
  // concatenation shifts to the empty match's start tick.
  c_empty_zero_delay: cover property (@(posedge clk)
                                      (cyc == 0) |-> a[->0:0] ##0 1'b1)
      empty_zero_delay_hits++;
  c_empty_one_delay: cover property (@(posedge clk)
                                     (cyc == 0) |-> a[->0:0] ##1 1'b1)
      empty_one_delay_hits++;

  c_exact_goto_zero: cover property (@(posedge clk)
                                     (cyc == 0) |-> a[->0] ##1 1'b1)
      exact_goto_hits++;
  c_exact_noncons_zero: cover property (@(posedge clk)
                                        (cyc == 0) |-> a[=0] ##1 noncons_done)
      exact_noncons_hits++;
  c_unbounded_goto_zero: cover property (@(posedge clk)
                                         (cyc == 0) |-> a[->0:$] ##1 goto_done)
      unbounded_zero_hits++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 10) begin
      `checkd(goto_hits, 3);
      `checkd(noncons_hits, 2);
      `checkd(empty_zero_delay_hits, 0);
      `checkd(empty_one_delay_hits, 1);
      `checkd(exact_goto_hits, 1);
      `checkd(exact_noncons_hits, 2);
      `checkd(unbounded_zero_hits, 3);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
