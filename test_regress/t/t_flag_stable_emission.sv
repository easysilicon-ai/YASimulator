// DESCRIPTION: Verilator: Stable emission across harmless hierarchy changes
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module Leaf;
  class Worker;
    int value = 7;
    function int read();
      return value;
    endfunction
  endclass
  initial begin
    Worker item;
    item = new;
    `checkd(item.read(), 7);
  end
endmodule

`ifdef DEEP
module Middle;
  Leaf inner();
endmodule
`endif

module t;
  bit a;
  bit b;
  A a_instance(a);
  B b_instance(b);
`ifdef DEEP
  Middle nested();
`else
  Leaf nested();
`endif
  initial begin
    #5;
    `checkd(a, 1);
    `checkd(b, 0);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
