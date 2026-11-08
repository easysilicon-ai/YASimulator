// DESCRIPTION: Verilator: Four-state task write updates a module port expression
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module sink (
    input logic clk
);
  integer edges = 0;
  always @(posedge clk) ++edges;
endmodule

module t;
  logic source = 1'b1;
  logic cfg = 1'b0;
  logic enable = 1'b0;

  sink sink_i (.clk(source & enable));

  task update_enable;
    enable = cfg;
  endtask

  always @(cfg) update_enable();

  initial begin
    #1;
    cfg = 1'b1;
    #1;
    if (sink_i.edges != 1) begin
      $display("%%Error: task write did not update port expression, edges=%0d", sink_i.edges);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
