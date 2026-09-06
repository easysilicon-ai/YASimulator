// DESCRIPTION: Verilator: unsupported composed nonconsecutive range diagnostic
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input bit clk,
    input bit a,
    input bit b,
    input bit c
);
  // A nonconsecutive range below an unsupported composition must not be treated as one Boolean
  // endpoint, and the diagnostic path must leave a well-formed AST.
  initial begin
    a_noncons_range_composition: assert property (@(posedge clk)
        (a[=1:2] throughout (b ##1 c)));
  end
endmodule
