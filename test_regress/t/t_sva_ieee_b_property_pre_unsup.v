// DESCRIPTION: Verilator: property composition AssertPre diagnostics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input bit clk,
    input bit a,
    input bit b,
    input bit c,
    input bit d
);
  // Procedural concurrent assertions with an independent explicit clock use the per-activation
  // process backend.  These three shapes therefore exercise AssertPre rather than the static NFA.
  initial begin
    // A multi-endpoint followed-by operand needs a property-level reduction policy before it can
    // participate in another property operator.  The common single-outcome form is supported.
    a_followed_nested: assert property (@(posedge clk)
        a |-> (((b ##[1:2] c) #-# d) or a));

    // A pass action needs one selected result from property if.  The unbounded branch is not a
    // finite property-control tree.
    a_property_if_nonlinear: assert property (@(posedge clk)
        if (a) ((b ##[1:$] c) within (d ##[1:$] a)) else d)
      $display("unexpected property-if pass");

    // A top-level sequence has 3*3 endpoint paths, above this regression's unroll limit of four.
    a_sequence_limit: assert property (@(posedge clk)
        a ##[1:3] (b ##[1:3] c));
  end
endmodule
