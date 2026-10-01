// DESCRIPTION: Verilator: Unsupported explicit cross selections are diagnosed
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit a;
  bit b;

  covergroup cg;
    cp_a: coverpoint a { bins zero = {0}; bins one = {1}; }
    cp_b: coverpoint b { bins zero = {0}; bins one = {1}; }
    x: cross cp_a, cp_b {
      bins missing = binsof(not_here);
      bins dynamic = binsof(cp_a) intersect {a};
      bins hidden_dynamic = binsof(cp_a) intersect {2}
                            && binsof(cp_b) intersect {b};
    }
  endgroup
endmodule
