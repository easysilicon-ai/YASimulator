// DESCRIPTION: Verilator: IEEE 1800 SVA illegal delay diagnostics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk;
  int runtime_delay;

  // SVA-037: A cycle-delay lower bound cannot be negative.
  a_sva_037: assert property (@(posedge clk) 1'b1 |-> ##[-1:3] 1'b1);

  // SVA-038: A finite cycle-delay high bound cannot be below its low bound.
  a_sva_038: assert property (@(posedge clk) 1'b1 |-> ##[5:2] 1'b1);

  // SVA-039: Cycle-delay bounds must be elaboration-time constants.
  a_sva_039: assert property (@(posedge clk) 1'b1 |-> ##[1:runtime_delay] 1'b1);
endmodule
