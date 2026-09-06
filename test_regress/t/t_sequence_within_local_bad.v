// DESCRIPTION: Verilator: Illegal local-variable flow through sequence within
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk,
    input a
);
  property p_sibling_reference;
    int saved;
    @(posedge clk)
        (((a, saved = 1) ##[1:2] a) within
         ((a && saved == 0) ##2 a));
  endproperty

  // A value assigned by the inner operand cannot be read by the parallel outer operand.
  assert property (p_sibling_reference);

  property p_blocked_flow;
    int saved;
    @(posedge clk)
        (((a, saved = 1) ##[1:2] a) within
         ((a, saved = 2) ##2 a)) |->
            saved == 1;
  endproperty

  // Assignment in both intersect operands blocks the local from flowing to the consequent.
  assert property (p_blocked_flow);
endmodule
