// DESCRIPTION: Verilator: Finite intersect endpoint expansion limit
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk,
    input a
);
  property p;
    int saved;
    @(posedge clk)
        (((a, saved = 1) ##[1:4] a) intersect
         (a ##[1:4] a));
  endproperty

  assert property (p);

  property p_disjoint;
    int saved;
    @(posedge clk)
        (((a, saved = 1) ##1 a) intersect
         (a ##3 a));
  endproperty

  // Match-item side effects cannot be optimized away merely because the two
  // operands have no common endpoint.
  assert property (p_disjoint);

  property p_nested_limit;
    @(posedge clk)
        (((a ##[1:2] a) and
          (a ##[1:2] a)) intersect
         (a ##1 a));
  endproperty

  // The recursive endpoint plan has four candidate pairs, exceeding the cap.
  assert property (p_nested_limit);
endmodule
