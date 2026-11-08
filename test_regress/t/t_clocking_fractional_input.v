// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/10ps

module t;
  bit clk = 0;
  bit data = 0;

  always #1 clk = ~clk;

  clocking cb @(posedge clk);
    input #0.1 data;
  endclocking

  initial begin
    #0.8 data = 1;
    #0.15 data = 0;
    @(cb);
    if (cb.data !== 1) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
