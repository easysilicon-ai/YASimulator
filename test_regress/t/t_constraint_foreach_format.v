// DESCRIPTION: Verilator: Nested foreach formatting preserves live outer SMT arguments
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin \
   $write("%%Error: %s:%0d: got=%0d expected=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class Item;
  rand bit [4:0] kind;
  rand bit [1:0] data[];
  int unsigned length;
  bit [4:0] target;

  constraint c {
    data.size() == length;
    if (kind == target) {
      foreach (data[i]) data[i] == 2'b00;
    } else {
      foreach (data[i]) data[i] == 2'b11;
    }
  }
endclass

module t;
  initial begin
    Item item;
    int result;
    bit [4:0] requested;
    item = new;
    // The enclosing 5-bit comparison remains live while foreach emits 32-bit indices.
    // Reusing its formatting slot changes the SMT operand's width and its value.
    for (int iteration = 0; iteration < 24; ++iteration) begin
      item.length = iteration % 5;
      item.target = 5'(17 + iteration % 7);
      requested = item.target ^ 5'(iteration & 1);
      result = item.randomize() with { kind == requested; };
      `checkd(result, 1);
      `checkd(item.kind, requested);
      `checkd(item.data.size(), item.length);
      foreach (item.data[i]) begin
        `checkd(item.data[i], requested == item.target ? 2'b00 : 2'b11);
      end
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
