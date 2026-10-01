// DESCRIPTION: Verilator: Reject transition array expansion that is not implemented yet
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit [2:0] state;

  covergroup cg;
    cp: coverpoint state {
      bins multiple[] = (0, 1 => 2);
      bins ranged[] = ([0:1] => 2);
    }
  endgroup

  cg cg_inst = new;
endmodule
