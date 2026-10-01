// DESCRIPTION: Verilator: start/stop gates automatic event-based covergroup sampling
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  bit value = 0;

  covergroup cg @(posedge clk);
    option.per_instance = 1;
    cp: coverpoint value { bins zero = {0}; bins one = {1}; }
  endgroup

  cg inst = new;

  initial begin
    inst.stop();
    #1 clk = 1;
    #1;
    if (inst.get_inst_coverage() != 0.0) $stop;

    clk = 0;
    value = 1;
    inst.start();
    #1 clk = 1;
    #1;
    if (inst.get_inst_coverage() != 50.0) $stop;

    clk = 0;
    value = 0;
    inst.stop();
    #1 clk = 1;
    #1;
    if (inst.get_inst_coverage() != 50.0) $stop;

    clk = 0;
    inst.start();
    #1 clk = 1;
    #1;
    if (inst.get_inst_coverage() != 100.0) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
