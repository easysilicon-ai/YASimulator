// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2019 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// A matching net redeclaration of an ANSI net port is legal.  The variable and
// duplicate internal declarations below are not.
module t (
    output good_o_w,
    output bad_o_r,
    output logic bad_o_logic
);

  wire good_o_w;
  reg bad_o_r;
  wire bad_o_logic;

  wire bad_w_r;
  reg bad_w_r;

  wire bad_r_w;
  reg bad_r_w;

endmodule
