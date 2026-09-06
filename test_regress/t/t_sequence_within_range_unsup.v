// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t (input clk);
  logic a, b, c, d;

  // Both finite and outer-truncated unbounded inner ranges are supported, but their compile-time
  // topology remains bounded by --assert-unroll-limit.
  assert property (@(posedge clk)
      (a ##[1:$] b) within (c ##5 d));

  assert property (@(posedge clk)
      (a ##[1:3] b) within (c ##5 d));

  // Duplicate endpoint lengths from multiple range sites still count as independent paths.
  assert property (@(posedge clk)
      ((a ##[1:2] b) ##[1:2] a) within (c ##[2:4] d));

  // An unbounded outer window cannot truncate the schedule and remains a true unbounded within
  // composition rather than a finite endpoint expansion.
  assert property (@(posedge clk)
      (a ##1 b) within (c ##[1:$] d));

endmodule
