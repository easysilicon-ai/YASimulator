// DESCRIPTION: Verilator: IEEE 1800 SVA-082 distinct sequence-or endpoints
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
  int hits = 0;

  always #1 clk = !clk;

  // SVA-082: Both legal sequence-or endpoints must be retained.
  cover sequence (@(posedge clk)
                  (((cyc == 1) ##1 (cyc == 2)) or
                   ((cyc == 1) ##2 (cyc == 3)))) hits++;

  // Two branches ending on the same tick are two matches, not one set-valued match.
  cover sequence (@(posedge clk)
                  (((cyc == 3) ##1 (cyc == 4)) or
                   ((cyc == 3) ##1 (cyc == 4)))) hits++;

  always @(posedge clk) begin
    cyc <= cyc + 1;
  end

  always @(negedge clk) begin
    if (cyc == 6) begin
      `checkd(hits, 4);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
