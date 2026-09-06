// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t (  /*AUTOARG*/
    // Inputs
    clk
);

  input clk;

  reg a = 0;
  reg b = 0;
  reg c = 0;

  // Followed-by is a property operator, not a sequence operator.  Nested
  // property use is covered by t_property_binary_temporal; keep this _bad
  // test for the genuinely illegal sequence-declaration placement.
  sequence s_bad;
    a #-# b;
  endsequence

endmodule
