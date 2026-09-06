// DESCRIPTION: Verilator: IEEE 1800 unsupported cross-clock properties
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
module t(input clk, input clk2, input a, input b);

  sequence no_leading_clock_s;
    @(posedge clk2) b;
  endsequence

  // SVA-150: The explicit clock in a named instance does not flow out of that instance, so
  // this enclosing concatenation has no semantic leading clock.
  assert property (a ##1 no_leading_clock_s);
endmodule
