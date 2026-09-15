// DESCRIPTION: Verilator: Sampled references to optimized constant-pool tables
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
  bit [4:0] index = 0;
  bit table_value;
  int hits = 0;

  always_comb begin
    unique case (index)
      0: table_value = 0;
      1: table_value = 1;
      2: table_value = 0;
      3: table_value = 1;
      4: table_value = 1;
      5: table_value = 0;
      6: table_value = 1;
      7: table_value = 0;
      8: table_value = 1;
      9: table_value = 1;
      10: table_value = 0;
      11: table_value = 0;
      12: table_value = 1;
      13: table_value = 0;
      14: table_value = 0;
      15: table_value = 1;
      16: table_value = 0;
      17: table_value = 1;
      18: table_value = 1;
      19: table_value = 0;
      20: table_value = 0;
      21: table_value = 1;
      22: table_value = 0;
      23: table_value = 1;
      24: table_value = 1;
      25: table_value = 0;
      26: table_value = 0;
      27: table_value = 1;
      28: table_value = 0;
      29: table_value = 1;
      30: table_value = 1;
      default: table_value = 0;
    endcase
  end

  c_table: cover property (@(posedge clk) table_value) hits++;

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  initial begin
    index = 1;
    tick();
    index = 2;
    tick();
    index = 3;
    tick();
    `checkd(hits, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
