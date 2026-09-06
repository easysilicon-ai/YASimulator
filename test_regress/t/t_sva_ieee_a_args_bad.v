// DESCRIPTION: Verilator: IEEE 1800 missing sequence argument diagnostic
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk;

  sequence seq_sva_061(required_actual);
    required_actual;
  endsequence

  // SVA-061: Omitting a required actual argument is illegal.
  a_sva_061: assert property (@(posedge clk) seq_sva_061())
    ; else $error("SVA-061 missing actual unexpectedly ran");
endmodule
