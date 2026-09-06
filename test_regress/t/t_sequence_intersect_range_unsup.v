// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  logic a, b, c, d, e;

  default clocking @(posedge clk);
  endclocking

  // Two ranged cycle delays in one intersect operand cannot be represented by
  // the current contiguous match-length analysis.  The outer sequence-or keeps
  // this nested composition on the NFA diagnostic path.
  assert property (((a ##[1:3] b ##[1:2] c) intersect (d ##2 e)) or 1'b0);

  // Both operands have multiple common lengths and internal sequence structure.
  assert property (((a ##[1:3] (b ##1 c)) intersect (d ##[2:4] e)) or 1'b0);

  // The two operands share only length two, but `throughout` prevents the
  // fixed-length realization from flattening into plain Boolean checks.
  assert property (((a ##[1:2] b) intersect (c throughout (d ##2 e))) or 1'b0);

endmodule
