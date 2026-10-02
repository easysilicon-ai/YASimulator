// DESCRIPTION: Verilator: Four-state randc values are known and cyclic
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class randc_item;
  randc logic [1:0] code = 2'bxx;
endclass

module t;
  initial begin
    randc_item item;
    int counts[4];
    logic [1:0] bad_index;
    bad_index = 2'bxx;
    item = new;
    repeat (4) begin
      if (item.randomize() == 0) $stop;
      if ($isunknown(item.code)) $stop;
      counts[item.code]++;
    end
    foreach (counts[i]) if (counts[i] != 1) $stop;
    if (counts[bad_index] !== 0) $stop;
    counts[bad_index] = 99;
    foreach (counts[i]) if (counts[i] != 1) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
