// DESCRIPTION: Verilator: Temporal assertion process requiring timing

// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
  input logic clk,
  input logic a,
  input logic b
);
  assert property (@(posedge clk) a until b);
endmodule
