// DESCRIPTION: Verilator: Cross selection over a wide explicitly-sized array bin
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [63:0] value;
  bit flag;

  covergroup cg;
    cp_value: coverpoint value {
      bins parts[16] = {[64'h0 : 64'hffff_ffff_ffff_ffff]};
    }
    cp_flag: coverpoint flag;
    cx: cross cp_value, cp_flag {
      ignore_bins all_ones = binsof(cp_value) intersect {64'hffff_ffff_ffff_ffff};
    }
  endgroup

  initial begin
    cg cov;
    cov = new;
    value = 0;
    flag = 0;
    cov.sample();
    value = '1;
    flag = 1;
    cov.sample();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
