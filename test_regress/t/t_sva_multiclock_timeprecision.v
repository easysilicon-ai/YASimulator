// DESCRIPTION: Verilator: Multiclock strict handoff uses scheduler precision
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
module t;
  timeunit 1ns;
  timeprecision 1ps;

  bit clk0 = 0;
  bit clk1 = 0;
  bit a = 0;
  bit b = 0;
  int hits = 0;

  // Both clock edges are in language-level $time==1, but the clk1 edge at 1.2ns is the nearest
  // strictly subsequent destination tick after the simultaneous 1.1ns source/destination tick.
  c_strict: cover property (@(posedge clk0) a |=> @(posedge clk1) b) hits++;

  initial begin
    #1090ps;
    a = 1;
    b = 1;
    #10ps;
    clk0 = 1;
    clk1 = 1;
    #10ps;
    clk0 = 0;
    clk1 = 0;
    a = 0;
    #90ps clk1 = 1;
    #10ps clk1 = 0;
    #10ps;
    if (hits != 1) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
