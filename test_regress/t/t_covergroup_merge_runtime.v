// DESCRIPTION: Verilator: Merge covergroup coverage from independent simulation runs
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic value;

  covergroup cg;
    cp: coverpoint value {
      bins zero = {0};
      bins one = {1};
    }
  endgroup

  cg cg_inst;
  initial begin
    cg_inst = new;
    value = $test$plusargs("CASE1");
    cg_inst.sample();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
