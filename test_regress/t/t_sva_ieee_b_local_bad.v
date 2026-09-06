// DESCRIPTION: Verilator: IEEE 1800 illegal SVA local-variable matrix B tests
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  bit a;

  property prop_sva096;
    int hidden;
    @(posedge clk) (a, hidden = 1) |-> hidden == 1;
  endproperty

  // SVA-096: A property local is not visible outside its declaration.
  initial $display("%0d", hidden);

endmodule
