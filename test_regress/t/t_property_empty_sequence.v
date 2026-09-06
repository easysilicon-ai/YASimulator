// DESCRIPTION: Verilator: SVA empty-match concatenation semantics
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
    input clk
);
  int cyc = 0;
  bit a;
  int empty_left_hits = 0;
  int empty_right_hits = 0;
  int empty_zero_hits = 0;
  int empty_nonoverlap_hits = 0;

  // SVA-044/SVA-051, IEEE 1800-2023 16.9.2.1: empty ##1 seq is equivalent to
  // ##0 seq.
  c_empty_left: cover property (@(posedge clk) a[*0] ##1 (cyc == 2))
      empty_left_hits++;

  // IEEE 1800-2023 16.9.2.1: seq ##1 empty is equivalent to seq ##0 true.
  c_empty_right: cover property (@(posedge clk) (cyc == 3) ##1 a[*0])
      empty_right_hits++;

  // empty ##0 seq never matches. Keep it in an OR with a nondegenerate branch so the complete
  // sequence remains legal as a property under IEEE 1800-2023 16.12.22.
  c_empty_zero: cover property (@(posedge clk)
                                (a[*0] ##0 1'b1) or (cyc == 5))
      empty_zero_hits++;

  // An empty-only antecedent is legal for |=>; its implicit ##1 reduces by one clock tick.
  c_empty_nonoverlap: cover property (@(posedge clk) a[*0] |=> (cyc == 4))
      empty_nonoverlap_hits++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 8) begin
      `checkd(empty_left_hits, 1);
      `checkd(empty_right_hits, 1);
      `checkd(empty_zero_hits, 1);
      `checkd(empty_nonoverlap_hits, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
