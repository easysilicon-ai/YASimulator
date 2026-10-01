// DESCRIPTION: Verilator: VCS-compatible automatic class method prototypes
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

virtual class Base;
  pure virtual task automatic perform();
endclass

class Derived extends Base;
  int result;
  extern function automatic int value();

  virtual task automatic perform();
    result = value();
  endtask
endclass

function automatic int Derived::value();
  return 7;
endfunction

module t;
  initial begin
    Derived obj;
    obj = new;
    obj.perform();
    `checkd(obj.result, 7);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
