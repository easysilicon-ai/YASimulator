// DESCRIPTION: Verilator: Four-state expression connected to a submodule input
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
  int edges = 0;

  always @(posedge clk or negedge clk) begin
    if (!$isunknown(clk)) ++edges;
  end
endmodule

module middle (
    input logic clk,
    input logic enable
);
  child u_child (.clk(clk & enable));
endmodule

module task_wire_parent;
  logic task_clk;
  logic enable = 1;
  logic alternate_enable = 0;

  child u_child (.clk(task_clk & (enable | alternate_enable)));

  task automatic drive_clock;
    task_clk = 0;
    #1 task_clk = 1;
    #1 task_clk = 0;
    #1 task_clk = 1;
    #1 task_clk = 0;
  endtask

  initial drive_clock();
endmodule

module t;
  logic source = 0;
  logic enable = 1;
  bit bit_source = 0;
  bit bit_enable = 1;

  child u_child (.clk(source & enable));
  middle u_middle (
      .clk(source & enable),
      .enable(enable)
  );
  child u_bit_child (.clk(bit_source & bit_enable));
  task_wire_parent u_task_wire_parent ();

  initial begin
    #1 source = 1;
    bit_source = 1;
    #1 source = 0;
    bit_source = 0;
    #1 source = 1;
    bit_source = 1;
    #1 source = 0;
    bit_source = 0;
    #1;
    `checkd(u_child.edges, 5);
    `checkd(u_middle.u_child.edges, 5);
    `checkd(u_bit_child.edges, 4);
    `checkd(u_task_wire_parent.u_child.edges, 5);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
