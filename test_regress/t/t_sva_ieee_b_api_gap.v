// DESCRIPTION: Verilator: IEEE 1800 SVA assertion API matrix B smoke test
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  int fails_a = 0;
  int fails_b = 0;

  always #1 clk = ~clk;

  a_selected: assert property (@(posedge clk) 1'b0) else fails_a++;
  a_peer: assert property (@(posedge clk) 1'b0) else fails_b++;

  initial begin
    // Recursive scope/level selection must coexist with VPI-enabled model generation. Assertion
    // object discovery and callbacks remain covered as API smoke points SVA-157 through SVA-160.
    $assertoff(1, t);
    $asserton;

  end
endmodule
