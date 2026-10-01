// DESCRIPTION: Verilator: Explicit coverage bin array size bounds
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  int size_var;
  logic [3:0] value;
  covergroup cg;
    cp: coverpoint value {
      bins nonconst[size_var] = {1, 2};
      bins zero[0] = {1, 2};
      bins oversized[1001] = {1, 2};
    }
  endgroup
  cg coverage = new;
endmodule
