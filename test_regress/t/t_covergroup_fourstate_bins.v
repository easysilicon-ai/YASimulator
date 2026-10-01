// DESCRIPTION: Verilator: Four-state covergroup bin matching
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkr(gotv,expv) do if ((gotv) != (expv)) begin $write("%%Error: %s:%0d: got=%f exp=%f\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  logic [1:0] value;
  logic cross_enable;
  bit cross_side;

  covergroup cg;
    option.per_instance = 1;
    cp: coverpoint value {
      bins zero = {2'b00};
      bins one = {2'b11};
      bins unknown = {2'b0x};
      bins highz = {2'b0z};
    }
  endgroup

  covergroup cg_wild;
    option.per_instance = 1;
    cp: coverpoint value {
      wildcard bins defined_zero = {2'b0?};
      wildcard bins unknown_high = {2'bx?};
    }
  endgroup

  covergroup cg_array;
    option.per_instance = 1;
    cp: coverpoint value { bins xz[] = {2'b0x, 2'b0z}; }
  endgroup

  covergroup cg_transition;
    option.per_instance = 1;
    cp: coverpoint value {
      bins x_to_z = (2'b0x => 2'b0z);
      wildcard bins zero_to_one = (2'b0? => 2'b1?);
      wildcard bins zigzag = (2'b0? => 2'b1? => 2'b0?);
      wildcard ignore_bins ignored = (2'b10 => 2'b10);
      wildcard illegal_bins invalid = (2'b11 => 2'b11);
    }
  endgroup

  covergroup cg_cross_bin_iff;
    option.per_instance = 1;
    cp_value: coverpoint value { bins zero = {2'b00}; }
    cp_side: coverpoint cross_side { bins one = {1}; }
    guarded_cross: cross cp_value, cp_side {
      bins zero_one = binsof(cp_value.zero) && binsof(cp_side.one)
                      iff (cross_enable);
    }
  endgroup

  initial begin
    cg exact_bins;
    cg_wild wildcard_bins;
    cg_array array_bins;
    cg_transition transition_bins;
    cg_cross_bin_iff guarded;
    exact_bins = new;
    wildcard_bins = new;
    array_bins = new;
    transition_bins = new;
    guarded = new;
    value = 2'b00;
    exact_bins.sample();
    wildcard_bins.sample();
    value = 2'b11;
    exact_bins.sample();
    wildcard_bins.sample();
    value = 2'b0x;
    exact_bins.sample();
    wildcard_bins.sample();
    array_bins.sample();
    value = 2'b0z;
    exact_bins.sample();
    wildcard_bins.sample();
    array_bins.sample();
    value = 2'bxz;
    wildcard_bins.sample();
    value = 2'b00;
    cross_side = 1;
    cross_enable = 1'bx;
    guarded.sample();
    cross_enable = 1'bz;
    guarded.sample();
    cross_enable = 0;
    guarded.sample();
    cross_enable = 1;
    guarded.sample();
    value = 2'b0x;
    transition_bins.sample();
    value = 2'b0z;
    transition_bins.sample();
    value = 2'b00;
    transition_bins.sample();
    value = 2'b11;
    transition_bins.sample();
    value = 2'b0x;
    transition_bins.sample();
    value = 2'b0z;
    transition_bins.sample();
    value = 2'b10;
    transition_bins.sample();
    value = 2'b0x;
    transition_bins.sample();
    value = 2'b1z;
    transition_bins.sample();
    `checkr(exact_bins.get_inst_coverage(), 100.0);
    `checkr(wildcard_bins.get_inst_coverage(), 100.0);
    `checkr(array_bins.get_inst_coverage(), 100.0);
    `checkr(transition_bins.get_inst_coverage(), 100.0);
    `checkr(guarded.get_inst_coverage(), 100.0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
