// DESCRIPTION: Verilator: Four-state continuous assignment to hierarchical net
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

module child (
    input logic clk
);
  wire inhibit;
  wire gated_clk = clk & ~inhibit;
  int edges = 0;

  always @(posedge gated_clk) ++edges;
endmodule

module t;
  logic clk = 0;
  logic inhibit = 0;

  child u_child (clk);
  assign u_child.inhibit = inhibit;

  always #1 clk = ~clk;

  initial begin
    #4;
    `checkd(u_child.inhibit, 0);
    `checkd(u_child.edges, 2);
    inhibit = 1;
    #4;
    `checkd(u_child.inhibit, 1);
    `checkd(u_child.edges, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
