// DESCRIPTION: Verilator: Four-state clocking output changes involving X/Z
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic clk = 0;
  logic driven;
  int cycle = 0;

  initial forever #5 clk = ~clk;

  clocking cb @(posedge clk);
    output #0 driven;
  endclocking

  always @(posedge clk) begin
    cycle <= cycle + 1;
    if (cycle == 0) begin
      if (driven !== 1'bx) $stop;
      #1 cb.driven <= 1'b1;
    end else if (cycle == 1) begin
      #1;
      if (driven !== 1'b1) $stop;
      cb.driven <= 1'bx;
    end else if (cycle == 2) begin
      #1;
      if (driven !== 1'bx) $stop;
      cb.driven <= 1'bz;
    end else if (cycle == 3) begin
      #1;
      if (driven !== 1'bz) $stop;
      cb.driven <= 1'b0;
    end else if (cycle == 4) begin
      #1;
      if (driven !== 1'b0) $stop;
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
