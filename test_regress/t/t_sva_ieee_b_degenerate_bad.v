// DESCRIPTION: Verilator: IEEE 1800 SVA-133 degenerate property diagnostic
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
module t(input clk, input a);
  // SVA-052/SVA-133: An empty-only antecedent is degenerate at implication.
  assert property (@(posedge clk) a[*0] |-> 1'b1);
endmodule
