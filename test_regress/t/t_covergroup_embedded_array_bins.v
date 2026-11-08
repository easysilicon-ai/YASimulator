// DESCRIPTION: Verilator: Embedded covergroup with multiple constructor-dependent array bins
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class Monitor;
  int unsigned max_value;
  bit [7:0] sampled;

  covergroup cg;
    option.per_instance = 1;
    cp: coverpoint sampled {
      bins zero = {0};
      bins below_max[] = {[1 : max_value - 1]};
      bins at_max[] = {max_value};
    }
  endgroup

  covergroup sized_cg;
    option.per_instance = 1;
    cp: coverpoint sampled {
      bins grouped[1] = {[1 : max_value]};
    }
  endgroup

  function new(int unsigned max_value);
    this.max_value = max_value;
    cg = new;
    sized_cg = new;
    // Bin expressions are frozen by construction, not read again while sampling.
    this.max_value = 0;
  endfunction

  function void observe(bit [7:0] value);
    sampled = value;
    cg.sample();
    sized_cg.sample();
  endfunction
endclass

module t;
  initial begin
    Monitor mon;
    mon = new(4);
    mon.observe(0);
    if (mon.cg.get_inst_coverage() != 20.0) $stop;
    mon.observe(1);
    if (mon.cg.get_inst_coverage() != 40.0) $stop;
    if (mon.sized_cg.get_inst_coverage() != 100.0) $stop;
    mon.observe(2);
    if (mon.cg.get_inst_coverage() != 60.0) $stop;
    mon.observe(3);
    if (mon.cg.get_inst_coverage() != 80.0) $stop;
    mon.observe(4);
    if (mon.cg.get_inst_coverage() != 100.0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
