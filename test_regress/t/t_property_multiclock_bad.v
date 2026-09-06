// DESCRIPTION: Verilator: Multiclocked property without a semantic leading clock
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t(input clk, input a, input b);
  sequence clocked_s;
    @(posedge clk) b;
  endsequence

  // The clock on clocked_s does not flow out of the named sequence instance.
  // Therefore the enclosing concatenation has no semantic leading clock.
  assert property (a ##1 clocked_s);
endmodule
