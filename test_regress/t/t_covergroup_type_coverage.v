// DESCRIPTION: Verilator: Covergroup type coverage pools hits across instances
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkr(gotv,expv) do if ((gotv) != (expv)) begin $write("%%Error: %s:%0d: got=%f exp=%f\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  bit value;

  covergroup cg;
    option.per_instance = 1;
    option.get_inst_coverage = 1;
    type_option.merge_instances = 1;
    cp: coverpoint value { bins zero = {0}; bins one = {1}; }
  endgroup

  covergroup cg_at_least;
    option.per_instance = 1;
    option.get_inst_coverage = 1;
    type_option.merge_instances = 1;
    option.at_least = 2;
    cp: coverpoint value { bins zero = {0}; bins one = {1}; }
  endgroup

  covergroup cg_average;
    option.per_instance = 1;
    cp: coverpoint value { bins zero = {0}; bins one = {1}; }
  endgroup

  covergroup cg_merge_default;
    type_option.merge_instances = 1;
    cp: coverpoint value { bins zero = {0}; bins one = {1}; }
  endgroup

  covergroup cg_type_goal;
    type_option.goal = 50;
    cp: coverpoint value { bins zero = {0}; bins one = {1}; }
  endgroup

  covergroup cg_zero_weight;
    option.weight = 0;
    cp: coverpoint value { bins zero = {0}; bins one = {1}; }
  endgroup

  initial begin
    cg first, second, empty;
    cg_at_least once_a, once_b;
    cg_average average_a, average_b;
    cg_merge_default merged_a, merged_b;
    cg_type_goal type_goal_a, type_goal_b;
    cg_zero_weight ignored;

    first = new;
    second = new;
    empty = new;
    `checkr(cg::get_coverage(), 0.0);
    value = 0;
    first.sample();
    `checkr(first.get_inst_coverage(), 50.0);
    `checkr(second.get_inst_coverage(), 0.0);
    `checkr(cg::get_coverage(), 50.0);
    value = 1;
    second.sample();
    `checkr(cg::get_coverage(), 100.0);
    `checkr(empty.get_inst_coverage(), 0.0);

    once_a = new;
    once_b = new;
    value = 0;
    once_a.sample();
    once_b.sample();
    `checkr(once_a.get_inst_coverage(), 0.0);
    `checkr(cg_at_least::get_coverage(), 50.0);

    average_a = new;
    average_b = new;
    value = 0;
    average_a.sample();
    value = 1;
    average_a.sample();
    `checkr(average_a.get_inst_coverage(), 100.0);
    `checkr(average_b.get_inst_coverage(), 0.0);
    `checkr(cg_average::get_coverage(), 50.0);
    average_b.option.weight = 3;
    `checkr(cg_average::get_coverage(), 25.0);

    merged_a = new;
    merged_b = new;
    value = 0;
    merged_a.sample();
    `checkr(cg_merge_default::get_coverage(), 50.0);
    `checkr(merged_a.get_inst_coverage(), 50.0);
    `checkr(merged_b.get_inst_coverage(), 50.0);

    type_goal_a = new;
    type_goal_b = new;
    value = 0;
    type_goal_a.sample();
    `checkr(cg_type_goal::get_coverage(), 50.0);

    ignored = new;
    `checkr(cg_zero_weight::get_coverage(), 100.0);
    `checkr(ignored.get_inst_coverage(), 100.0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
