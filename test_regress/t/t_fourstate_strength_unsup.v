// DESCRIPTION: Verilator: Unequal strengths on a four-state multi-driver net
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic select;
  wire logic value;

  assign (strong1, strong0) value = select ? 1'b1 : 1'bz;
  assign (weak1, weak0) value = select ? 1'b0 : 1'bz;
endmodule
