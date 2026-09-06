// DESCRIPTION: Verilator: IEEE 1800 cyclic sequence diagnostic
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk;

  // SVA-028: A named sequence cannot have a cyclic dependency.
  sequence seq_sva_028_a;
    seq_sva_028_b;
  endsequence
  sequence seq_sva_028_b;
    seq_sva_028_a;
  endsequence

  a_sva_028: assert property (@(posedge clk) seq_sva_028_a)
    ; else $error("SVA-028 cyclic sequence unexpectedly ran");
endmodule
