// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  logic a, b;

  // A standalone exact repetition still uses static endpoint expansion. The count exceeds
  // --assert-unroll-limit; pre-fix this hung the compiler, now the diagnostic names the limit.
  assert property (@(posedge clk) a [* 25700000]);

  // Direct exact and unbounded antecedents use runtime per-attempt counters, so their mandatory
  // prefixes no longer expand compiler state and are not subject to the compile-time limit.
  assert property (@(posedge clk) a [* 25700000] |-> b);
  assert property (@(posedge clk) a [* 25700000:$] |-> b);

  // A finite repetition of a multi-cycle operand is lowered through endpoint paths. Keep that
  // expansion bounded and diagnose the specific implementation limit rather than falling back
  // to the generic multi-cycle-operand Unsupported path.
  assert property (@(posedge clk) (a ##1 b) [* 1025] |-> a);

endmodule
