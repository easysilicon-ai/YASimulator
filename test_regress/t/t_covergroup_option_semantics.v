// DESCRIPTION: Verilator: Covergroup option scoring and start/stop behavior
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkr(gotv,expv) do if ((gotv) != (expv)) begin $write("%%Error: %s:%0d: got=%f exp=%f\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  localparam int Width = 2;
  bit x;
  bit y;
  bit z;

  covergroup cg;
    option.per_instance = 1;
    cp_x: coverpoint x {
      option.weight = Width > 1;
      bins zero = {0};
      bins one = {1};
    }
    cp_y: coverpoint y {
      option.weight = 3;
      bins zero = {0};
      bins one = {1};
    }
    cp_z: coverpoint z {
      option.weight = Width < 1;
      bins one = {1};
    }
  endgroup

  covergroup gated;
    option.per_instance = 1;
    cp: coverpoint x { bins zero = {0}; bins one = {1}; }
  endgroup

  covergroup cg_goal;
    option.per_instance = 1;
    cp_x: coverpoint x {
      option.weight = 1;
      bins zero = {0};
      bins one = {1};
    }
    cp_y: coverpoint y {
      option.weight = 3;
      option.goal = 50;
      bins zero = {0};
      bins one = {1};
    }
  endgroup

  covergroup cg_group_goal;
    option.per_instance = 1;
    option.goal = 50;
    cp: coverpoint x { bins zero = {0}; bins one = {1}; }
  endgroup

  covergroup cg_ctor_option(bit include_second) with function sample(bit value);
    option.per_instance = 1;
    cp_first: coverpoint value { bins zero = {0}; }
    cp_second: coverpoint value {
      option.weight = include_second;
      bins one = {1};
    }
  endgroup

  initial begin
    cg weighted;
    gated switched;
    cg_goal goal_weighted;
    cg_group_goal group_goal;
    cg_ctor_option no_second;
    cg_ctor_option with_second;
    weighted = new;
    switched = new;
    goal_weighted = new;
    group_goal = new;
    no_second = new(0);
    with_second = new(1);
    no_second.sample(0);
    with_second.sample(0);
    `checkr(no_second.get_inst_coverage(), 100.0);
    `checkr(with_second.get_inst_coverage(), 50.0);

    x = 0;
    y = 0;
    weighted.sample();
    goal_weighted.sample();
    group_goal.sample();
    x = 1;
    weighted.sample();
    goal_weighted.sample();
    `checkr(weighted.get_inst_coverage(), 62.5);
    weighted.cp_y.option.weight = 0;
    `checkr(weighted.get_inst_coverage(), 100.0);
    weighted.cp_y.option.weight = 3;
    weighted.cp_x.option.at_least = 2;
    `checkr(weighted.get_inst_coverage(), 37.5);
    weighted.cp_x.option.at_least = 1;
    `checkr(weighted.get_inst_coverage(), 62.5);
    `checkr(goal_weighted.get_inst_coverage(), 100.0);
    `checkr(group_goal.get_inst_coverage(), 100.0);
    `checkr(cg_group_goal::get_coverage(), 100.0);
    group_goal.option.goal = 100;
    `checkr(group_goal.get_inst_coverage(), 50.0);
    group_goal.option.weight = 0;
    `checkr(group_goal.get_inst_coverage(), 100.0);

    switched.stop();
    x = 1;
    switched.sample();
    `checkr(switched.get_inst_coverage(), 0.0);
    switched.start();
    x = 0;
    switched.sample();
    `checkr(switched.get_inst_coverage(), 50.0);
    switched.stop();
    x = 1;
    switched.sample();
    `checkr(switched.get_inst_coverage(), 50.0);
    switched.set_inst_name("renamed_gated");

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
