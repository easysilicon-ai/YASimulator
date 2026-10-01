// DESCRIPTION: Verilator: Covergroup constructor-dependent array bin range
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit gate;

  covergroup cg(int count) with function sample(int value);
    option.per_instance = 1;
    cp: coverpoint value { bins values[] = {[0:count-1]}; }
  endgroup

  covergroup cg_gated(int count) with function sample(int value);
    option.per_instance = 1;
    cp: coverpoint value { bins values[] = {[0:count-1]} iff (gate); }
  endgroup

  covergroup cg_cross(int count) with function sample(int value, bit flag);
    option.per_instance = 1;
    cp_value: coverpoint value { bins values[] = {[0:count-1]}; }
    cp_flag: coverpoint flag { bins zero = {0}; bins one = {1}; }
    cx: cross cp_value, cp_flag;
  endgroup

  covergroup cg_signed(int low, int high) with function sample(int value);
    option.per_instance = 1;
    cp: coverpoint value { bins values[] = {[low:high]}; }
  endgroup

  initial begin
    cg first;
    cg second;
    cg_cross crossed;
    cg_signed signed_range;
    cg_gated gated;
    first = new(2);
    second = new(4);
    crossed = new(3);
    signed_range = new(-2, 2);
    gated = new(2);
    gate = 0;
    gated.sample(0);
    if (gated.get_inst_coverage() != 0.0) $stop;
    gate = 1;
    gated.sample(0);
    if (gated.get_inst_coverage() != 50.0) $stop;
    first.sample(0);
    second.sample(0);
    if (first.get_inst_coverage() != 50.0) $stop;
    if (second.get_inst_coverage() != 25.0) $stop;
    first.sample(1);
    second.sample(1);
    if (first.get_inst_coverage() != 100.0) $stop;
    if (second.get_inst_coverage() != 50.0) $stop;
    second.sample(2);
    second.sample(3);
    if (second.get_inst_coverage() != 100.0) $stop;
    for (int i = 0; i < 3; i++) begin
      crossed.sample(i, 0);
      crossed.sample(i, 1);
    end
    if (crossed.get_inst_coverage() != 100.0) $stop;
    signed_range.sample(-2);
    if (signed_range.get_inst_coverage() != 20.0) $stop;
    signed_range.sample(-1);
    signed_range.sample(0);
    signed_range.sample(1);
    signed_range.sample(2);
    if (signed_range.get_inst_coverage() != 100.0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
