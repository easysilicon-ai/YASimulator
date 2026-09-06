// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  logic a, b;

  // A finite outer endpoint can bound a nested within consequence, but an unbounded outer
  // window still needs an unbounded nonlinear endpoint composer.
  assert property (@(posedge clk) (a ##[1:2] b) [* 2:$]
                   |-> ((a ##1 b) within (a ##[1:$] b)));

endmodule
