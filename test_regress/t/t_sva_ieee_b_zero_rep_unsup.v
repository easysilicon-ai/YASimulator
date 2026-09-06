// DESCRIPTION: Verilator: zero sequence repetition AssertPre phase boundary
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input bit clk,
    input bit a,
    input bit b
);
  // This sequence is not empty because ##1 follows the empty goto repetition.  It is handled by
  // the static zero-minimum expansion before the process-only AssertPre repetition path.
  a_zero_goto: assert property (@(posedge clk) a[->0] ##1 b);
endmodule
