// DESCRIPTION: Verilator: Hierarchical event control on a derived four-state port
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module DerivedLeaf(input logic derived_clk, input logic reset);
  int both_edge_hits = 0;
  int value_change_hits = 0;

  always @(posedge derived_clk or negedge derived_clk or posedge reset) begin
    if (!reset) ++both_edge_hits;
  end

  always @(derived_clk) begin
    if (!reset) ++value_change_hits;
  end
endmodule

module DerivedChecker(input logic source_clk, input logic enable, input logic reset);
  wire derived_clk = source_clk & enable;
  DerivedLeaf tx(.derived_clk(derived_clk), .reset(reset));
endmodule

module HierMonitor(input logic source_clk, input logic enable, input logic reset);
  int outer_hits = 0;
  DerivedChecker dut_chk(.source_clk(source_clk), .enable(enable), .reset(reset));

  always @(dut_chk.tx.derived_clk or posedge reset) begin
    if (!reset) ++outer_hits;
  end
endmodule

module t;
  logic source_clk = 0;
  logic enable = 0;
  logic reset = 1;
  int sibling_hits = 0;
  HierMonitor monitor(.source_clk(source_clk), .enable(enable), .reset(reset));

  always @(monitor.dut_chk.tx.derived_clk) begin
    if (!reset) ++sibling_hits;
  end

  initial begin
    #1 enable = 1;
    #1 reset = 0;
    repeat (3) begin
      #1 source_clk = 1;
      #1 source_clk = 0;
    end
    #1;
    `checkd(monitor.dut_chk.tx.both_edge_hits, 6);
    `checkd(monitor.dut_chk.tx.value_change_hits, 6);
    `checkd(monitor.outer_hits, 6);
    `checkd(sibling_hits, 6);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
