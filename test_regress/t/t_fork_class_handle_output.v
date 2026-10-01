// DESCRIPTION: Forked task output must update the enclosing automatic class handle
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0);
// verilog_format: on

package p;
  class Item;
    int value;
    function new(int n);
      value = n;
    endfunction
  endclass

  task automatic get_item(output Item item);
    #1;
    item = new(42);
  endtask

  task automatic run;
    Item item;
    fork : outer_fork
      begin
        fork
          get_item(item);
          #20;
        join_any
        disable fork;
      end
    join
    `checkd(item == null, 0)
    `checkd(item.value, 42)
  endtask
endpackage

module t;
  initial begin
    p::run();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
