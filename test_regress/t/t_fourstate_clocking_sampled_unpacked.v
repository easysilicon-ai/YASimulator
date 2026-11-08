// DESCRIPTION: Verilator: Four-state clocking input sampling of unpacked arrays
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  timeunit 1ns;
  timeprecision 1ps;

  logic clk = 1'b0;
  logic [3:0] data[1:0];

  always #5ns clk = ~clk;

  clocking cb @(posedge clk);
    default input #1ns;
    input data;
  endclocking

  initial begin
    data[0] = 4'b10xz;
    data[1] = 4'bz001;
    @(cb);
    #1ps;
    if (cb.data[0] !== 4'b10xz) $stop;
    if (cb.data[1] !== 4'bz001) $stop;

    #1ns;
    data[0] = 4'b0z1x;
    data[1] = 4'b11x0;
    @(cb);
    #1ps;
    if (cb.data[0] !== 4'b0z1x) $stop;
    if (cb.data[1] !== 4'b11x0) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
