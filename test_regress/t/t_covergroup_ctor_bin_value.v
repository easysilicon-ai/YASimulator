// DESCRIPTION: Verilator: Covergroup constructor argument in a bin value
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  covergroup cg(int target) with function sample(int value);
    option.per_instance = 1;
    cp: coverpoint value { bins selected = {target}; }
  endgroup

  initial begin
    cg first;
    cg second;
    first = new(3);
    second = new(4);
    first.sample(3);
    second.sample(3);
    if (first.get_inst_coverage() != 100.0) $stop;
    if (second.get_inst_coverage() != 0.0) $stop;
    second.sample(4);
    if (second.get_inst_coverage() != 100.0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
