// DESCRIPTION: Verilator: Static scheduling of compiler-generated four-state edge calculations
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;

  logic raw_clk = 0;
  logic enable = 0;
  logic mode = 0;
  logic lane_mux = 0;
  int hits = 0;
  logic four_a = 0;
  logic four_b = 1;
  logic four_c = 0;
  int four_hits = 0;
  logic mix_clk = 0;
  logic mix_alt = 1;
  logic mix_enable = 0;
  logic mix_mode = 0;
  int mix_hits = 0;

  always #1 raw_clk = ~raw_clk;

  initial forever begin
    @(posedge ((raw_clk & enable) & (~mode) & (~lane_mux)));
    ++hits;
  end

  initial forever begin
    @(posedge ((four_a & four_b) & (~four_c)));
    ++four_hits;
  end

  initial begin
    #0.25 four_a = 1;
    #0.25 four_a = 0;
    #0.25 four_a = 1'bx;
    #0.25 four_a = 1;
    #0.25 four_a = 1'bz;
    #0.25 four_a = 1;
    #0.25 four_c = 1;
    #0.25 four_c = 0;
    #0.1;
    `checkd(four_hits, 5);
  end

  initial forever begin
    @(posedge mix_clk or negedge mix_alt
      or posedge ((mix_clk & mix_enable) & (~mix_mode)));
    ++mix_hits;
  end

  initial begin
    #0.15 mix_clk = 1;
    #0.15 mix_alt = 0;
    #0.15 mix_clk = 0;
    #0.15 mix_enable = 1;
    // Both the direct clock and complex expression rise in this time slot.
    #0.15 mix_clk = 1;
    #0.15 mix_mode = 1;
    #0.15 mix_clk = 0;
    #0.15 mix_alt = 1;
    #0.15 mix_alt = 0;
    #0.1;
    `checkd(mix_hits, 4);
  end

  initial begin
    #2.2 enable = 1;
    #1.1 lane_mux = 1;
    #1.1 lane_mux = 0;
    #1;
    `checkd(hits, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
