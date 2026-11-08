// DESCRIPTION: Verilator: Four-state constrained random arrays
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class array_item;
  rand int free_int[2];
  rand int fixed_int[2];
  rand logic [7:0] fixed_data[2];
  rand logic [7:0] dynamic_data[];
  constraint values {
    fixed_data[0] == 8'h12;
    fixed_data[1] == 8'h34;
    fixed_int[0] == 18;
    fixed_int[1] == 52;
    dynamic_data.size() == 2;
    dynamic_data[0] == 8'h40;
    dynamic_data[1] == 8'h41;
  }
  function new;
    fixed_data[0] = 'x;
    fixed_data[1] = 'z;
    // Start at the wrong size so the solver must resize both split A/B planes.
    dynamic_data = new[1];
    dynamic_data[0] = 'x;
  endfunction
endclass

module t;
  initial begin
    array_item item;
    item = new;
    if (item.randomize() == 0) $stop;
    if (item.fixed_int[0] != 18 || item.fixed_int[1] != 52) $stop;
    if (item.fixed_data[0] !== 8'h12 || item.fixed_data[1] !== 8'h34) $stop;
    if (item.dynamic_data.size() != 2) $stop;
    if (item.dynamic_data[0] !== 8'h40 || item.dynamic_data[1] !== 8'h41) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
