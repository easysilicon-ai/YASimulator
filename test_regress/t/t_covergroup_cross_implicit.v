// DESCRIPTION: Verilator: Implicit coverpoints in coverage crosses
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit a;
  bit b;
  bit c;

  covergroup cg;
    option.per_instance = 1;
    cp_a: coverpoint a {bins zero = {0}; bins one = {1};}
    ab: cross cp_a, b;
    bc: cross b, c;
  endgroup

  covergroup cg_sample with function sample(bit p, bit q);
    option.per_instance = 1;
    coverpoint p;
    pq: cross p, q;
  endgroup

  initial begin
    cg coverage;
    cg_sample sampled;
    coverage = new;
    sampled = new;
    a = 0;
    b = 0;
    c = 0;
    coverage.sample();
    a = 1;
    b = 1;
    c = 0;
    coverage.sample();
    a = 0;
    b = 1;
    c = 1;
    coverage.sample();
    sampled.sample(0, 0);
    sampled.sample(1, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
