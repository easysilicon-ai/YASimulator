// DESCRIPTION: Verilator: Dynamic coverage bounds with unequal operand widths
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class monitor;
  typedef logic signed [94:0] signed_value_t;
  int count;
  logic [6:0] value;
  bit [6:0] index_value;
  bit [94:0] lower_bound;
  bit [94:0] upper_bound;
  signed_value_t signed_value;
  int signed_lower;
  int signed_upper;

  covergroup mixed;
    cp: coverpoint value {
      bins low = {[1 : (1024'd2 ** count)-1]};
      bins high = {[(1024'd2 ** count) : $]};
    }
  endgroup

  covergroup singleton;
    cp: coverpoint value {
      bins maximum = {(1024'd2 ** count)-1};
      bins out_of_domain = {lower_bound};
    }
  endgroup

  covergroup signed_wide;
    cp: coverpoint signed_value {
      bins negative = {[signed_lower : -1]};
      bins nonnegative = {[0 : signed_upper]};
    }
  endgroup

  covergroup signed_singleton;
    cp: coverpoint signed_value { bins minimum = {signed_lower}; }
  endgroup

  covergroup indexed;
    cp: coverpoint index_value { bins entries[] = {[0 : count-1]}; }
  endgroup

  covergroup wide;
    cp: coverpoint value { bins selected = {[lower_bound : upper_bound]}; }
  endgroup

  function new(int n);
    count = n;
    lower_bound = 95'd1 << 64;
    upper_bound = lower_bound + 3;
    signed_lower = -2;
    signed_upper = 2;
    mixed = new;
    singleton = new;
    indexed = new;
    wide = new;
    signed_wide = new;
    signed_singleton = new;
  endfunction
endclass

module t;
  monitor mon;
  covergroup constructor_singleton(bit [94:0] bound) with function sample(bit [6:0] val);
    cp: coverpoint val { bins selected = {bound}; }
  endgroup
  constructor_singleton ctor;
  initial begin
    mon = new(3);
    ctor = new(95'd7);
    ctor.sample(7);
    if (ctor.get_inst_coverage() != 100.0) $stop;
`ifdef TEST_FOURSTATE
    mon.value = 'x;
    mon.mixed.sample();
    mon.singleton.sample();
    mon.value = 'z;
    mon.mixed.sample();
    mon.singleton.sample();
    if (mon.mixed.get_inst_coverage() != 0.0) $stop;
    if (mon.singleton.get_inst_coverage() != 0.0) $stop;
`endif
    mon.value = 1;
    mon.mixed.sample();
    if (mon.mixed.get_inst_coverage() != 50.0) $stop;
    mon.value = 8;
    mon.mixed.sample();
    if (mon.mixed.get_inst_coverage() != 100.0) $stop;
    mon.value = 0;
    mon.singleton.sample();
    if (mon.singleton.get_inst_coverage() != 0.0) $stop;
    mon.value = 7;
    mon.singleton.sample();
    if (mon.singleton.get_inst_coverage() != 50.0) $stop;
    for (int i = 0; i < 3; ++i) begin
      mon.index_value = 7'(i);
      mon.indexed.sample();
    end
    if (mon.indexed.get_inst_coverage() != 100.0) $stop;
    mon.value = 2;
    mon.wide.sample();
    if (mon.wide.get_inst_coverage() != 0.0) $stop;
    mon.signed_value = -95'sd1;
    mon.signed_wide.sample();
    if (mon.signed_wide.get_inst_coverage() != 50.0) $stop;
    mon.signed_value = 95'sd2;
    mon.signed_wide.sample();
    if (mon.signed_wide.get_inst_coverage() != 100.0) $stop;
    mon.signed_value = -95'sd2;
    mon.signed_singleton.sample();
    if (mon.signed_singleton.get_inst_coverage() != 100.0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
