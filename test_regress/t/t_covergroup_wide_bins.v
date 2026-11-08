// DESCRIPTION: Verilator: Functional coverage bins over wide coverpoints
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [99:0] value;

  covergroup cg;
    option.per_instance = 1;
    cp: coverpoint value {
      bins minimum = {0};
      bins middle = {[1 : (1024'd2 ** 100) - 2]};
      bins maximum = {(1024'd2 ** 100) - 1};
    }
  endgroup

  initial begin
    cg cov;
    cov = new;
    value = 0;
    cov.sample();
    if (cov.get_inst_coverage() != 100.0 / 3.0) $stop;
    value = 100'h1234_5678_9abc_def0;
    cov.sample();
    if (cov.get_inst_coverage() != 200.0 / 3.0) $stop;
    value = '1;
    cov.sample();
    if (cov.get_inst_coverage() != 100.0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
