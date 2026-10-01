// DESCRIPTION: Verilator: Reject unsupported covergroup transition repetition ranges
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [2:0] value;

  covergroup cg;
    cp: coverpoint value {
      bins consec = (0 => 1 [*2] => 2);
      bins consec_range = (0 => 1 [*2:3] => 2);
      bins goto_range = (0 => 1 [->2:3] => 2);
      bins noncons_range = (0 => 1 [=2:3] => 2);
    }
  endgroup

  cg inst = new;
endmodule
