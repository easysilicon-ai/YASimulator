// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

// Zero min count in a repetition range is IEEE-legal inside a nondegenerate
// sequence expression. Used directly as an implication consequent, however,
// the sequence admits an empty match and is illegal per 16.12.22.

module t;
  bit clk;
  bit a;
  bit b;

  property p_goto_zero_min;
    @(posedge clk) a |-> b [-> 0: 2];
  endproperty
  property p_nc_zero_min;
    @(posedge clk) a |-> b [= 0: 2];
  endproperty

  a_goto_zero_min :
  assert property (p_goto_zero_min);
  a_nc_zero_min :
  assert property (p_nc_zero_min);

  // Exact-zero repetitions are also empty and therefore invalid as complete properties.
  a_goto_exact_zero :
  assert property (@(posedge clk) b[->0]);
  a_nc_exact_zero :
  assert property (@(posedge clk) b[=0]);
endmodule
