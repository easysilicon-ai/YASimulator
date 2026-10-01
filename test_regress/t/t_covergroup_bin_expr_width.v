// DESCRIPTION: Verilator: Bin expressions whose roots change during widthing
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  localparam int BUS_DW = 32;
  int value;

  covergroup cg;
    cp: coverpoint value {
      bins full_word = {BUS_DW / 8};
      bins partial = {[0 : BUS_DW / 8 - 1]};
    }
  endgroup

  cg cov = new;
  initial begin
    value = 4;
    cov.sample();
    value = 3;
    cov.sample();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
