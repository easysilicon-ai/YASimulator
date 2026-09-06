// DESCRIPTION: Verilator: Finite sequence and endpoint expansion limit
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk,
    input a
);
  property p_limit;
    int saved;
    @(posedge clk)
        (((a, saved = 1) ##[1:3] a) and
         (a ##[1:3] a));
  endproperty

  assert property (p_limit);

  property p_unbounded;
    int saved;
    @(posedge clk)
        (((a, saved = 1) ##[1:$] a) and
         (a ##1 a));
  endproperty

  assert property (p_unbounded);

  property p_nested_limit;
    @(posedge clk)
        (((a ##[1:2] a) intersect
          (a ##[1:2] a)) and
         (a ##1 a));
  endproperty

  // The recursive endpoint plan has four candidate pairs, exceeding the cap.
  assert property (p_nested_limit);
endmodule
