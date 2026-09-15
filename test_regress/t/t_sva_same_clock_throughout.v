// DESCRIPTION: Verilator: Normalize matching clocks around throughout and intersect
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
  bit req = 0;
  bit gnt0 = 0;
  bit gnt1 = 0;
  bit guard = 0;
  int hits = 0;

  sequence seq;
    @(posedge clk) (req ##2 gnt0) intersect (req ##[1:3] gnt1);
  endsequence

  c_same_clock: cover property (@(posedge clk) guard throughout seq) hits++;

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  initial begin
    guard = 1;
    req = 1;
    tick();
    req = 0;
    tick();
    gnt0 = 1;
    gnt1 = 1;
    tick();
    gnt0 = 0;
    gnt1 = 0;
    guard = 0;
    tick();

    `checkd(hits, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
