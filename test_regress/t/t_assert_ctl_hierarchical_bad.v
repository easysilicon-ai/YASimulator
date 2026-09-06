// DESCRIPTION: Verilator: Bad hierarchical assertion-control target

// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
`ifdef TEST_TARGET_SHAPE
  logic targets[2];
  int index;

  initial begin
    $assertoff(0, targets[index]);
    $assertoff(0, index + 1);
  end
`else
  initial $assertoff(0, missing_scope);
`endif
endmodule
