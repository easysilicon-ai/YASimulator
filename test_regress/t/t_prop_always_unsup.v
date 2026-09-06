// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t (input clk);
  logic a;
  logic b;

  // Non-linear and excessively large temporal operands retain clean diagnostics.
  assert property (@(posedge clk) always [0:3] (a until b));
  assert property (@(posedge clk) always [0:3] ((a ##[1:2] b) |-> b));

endmodule
