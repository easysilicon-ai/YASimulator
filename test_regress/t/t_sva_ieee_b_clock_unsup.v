// DESCRIPTION: Verilator: IEEE 1800 unsupported SVA clock/API matrix B tests
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk,
    input clk2
);
  bit a;
  bit b;

  // SVA-137: Differently clocked maximal subsequences may only be joined by ##0 or ##1.
  assert property (@(posedge clk2) a ##2 @(posedge clk) b) else $error("BAD");

endmodule
