// DESCRIPTION: Verilator: Reject unsupported covergroup transition repetition
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [2:0] value;

  covergroup cg;
    cp: coverpoint value {
      bins consec_range = (6 [*1:2] => 7);
      bins consec_repeat = (4 [*2] => 5);
      bins goto_range = (0 => 1 [->1:2]);
      bins goto_repeat = (0 => 1 [->2]);
      bins noncons_range = (2 [=1:2] => 3);
      bins noncons_repeat = (2 [=1] => 3);
    }
  endgroup

  cg inst = new;
endmodule
