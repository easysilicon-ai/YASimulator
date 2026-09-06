// DESCRIPTION: Verilator: Illegal local-variable flow through sequence intersect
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
        (((a, saved = 1) ##[1:2] a) intersect
         ((a && saved == 0) ##[1:2] a));
  endproperty

  // A value assigned by one intersect operand cannot be read by its sibling.
  assert property (p_sibling_reference);

  property p_blocked_flow;
    int saved;
    @(posedge clk)
        (((a, saved = 1) ##[1:2] a) intersect
         ((a, saved = 2) ##[1:2] a)) |->
            saved == 1;
  endproperty

  // Assignment in both operands blocks the local from flowing to the consequent.
  assert property (p_blocked_flow);

  property p_nested_blocked_flow;
    int saved;
    @(posedge clk)
        ((((a, saved = 1) ##1 a) and
          ((a, saved = 2) ##1 a)) intersect
         (a ##1 a)) |->
            saved == 1;
  endproperty

  // Blocked flow from a nested parallel operand remains blocked at the outer endpoint.
  assert property (p_nested_blocked_flow);
endmodule
