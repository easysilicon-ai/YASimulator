// DESCRIPTION: Verilator: IEEE 1800 SVA nonconstant formal default smoke test
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk;
  int value;
  bit gate;

  default clocking cb @(posedge clk); endclocking

  // A property/sequence default expression is resolved in its declaration scope and cloned at
  // each assertion call site; it does not require an executable task wrapper.
  sequence seq_nonconstant_default(untyped x = value);
    x;
  endsequence
  assert property (seq_nonconstant_default());
endmodule
