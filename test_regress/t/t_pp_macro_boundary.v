// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define CONDITIONAL_STATEMENT(ARG) \
  `ifdef NEVER \
    $stop; \
  `else \
    ARG \
  `endif
// verilog_format: on

module t;
  initial begin
    `CONDITIONAL_STATEMENT($write("*-* All Finished *-*\n"); $finish;)end
endmodule
