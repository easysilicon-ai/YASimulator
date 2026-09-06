// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);

  logic a, b, c;

  default clocking cb @(posedge clk);
  endclocking

  // A cover sequence needs one action per range endpoint.  Keep the configured
  // limit deliberately below this two-endpoint expansion.
  cover sequence (a ##[1:2] (b ##1 c));

  // A wide Boolean range is handed from the compact NFA to the process-backed
  // all-endpoint producer.  Its 300 endpoints exceed this test's configured
  // expansion limit.
  cover sequence (a ##[1:300] b);

endmodule
