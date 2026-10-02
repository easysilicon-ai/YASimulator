// DESCRIPTION: Verilator: Four-state nested randomization rollback
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class nested_leaf;
  rand logic [7:0] data = 8'hxA;
endclass

class nested_failing_item;
  rand nested_leaf leaf;
  rand logic [7:0] fixed_data[2];
  constraint impossible {
    leaf.data == 8'h55;
    leaf.data == 8'h56;
    fixed_data[0] == 8'h10;
    fixed_data[1] == 8'h11;
  }
  function new;
    leaf = new;
    fixed_data[0] = 8'hx1;
    fixed_data[1] = 8'hz2;
  endfunction
endclass

module t;
  initial begin
    nested_failing_item item;
    item = new;
    if (item.randomize() != 0) $stop;
    if (item.leaf.data !== 8'hxA) $stop;
    if (item.fixed_data[0] !== 8'hx1) $stop;
    if (item.fixed_data[1] !== 8'hz2) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
