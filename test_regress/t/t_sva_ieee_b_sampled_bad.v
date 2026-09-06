// DESCRIPTION: Verilator: IEEE 1800 SVA-146 illegal inferred sampled function
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
module t(input a);
  // SVA-146: An inferred sampled-value function has no clock in this context.
  initial $display("%0d", $rose(a));
endmodule
