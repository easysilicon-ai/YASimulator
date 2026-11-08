// DESCRIPTION: Verilator: Process signatures on library virtual overrides
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class Derived extends library_process::Base;
  virtual function int value();
    return 2;
  endfunction
  virtual function int unused();
    return 4;
  endfunction
endclass

class Other;
  virtual function int unused();
    return 5;
  endfunction
endclass

module t;
  initial begin
    #100;
    $fatal(1, "Library state-change event did not complete nested fork");
  end
  initial begin
    Derived item;
    library_process::Base base;
    Other other;
    library_process::Link link;
    int task_value;
    item = new;
    base = item;
    other = new;
    #1;
    `checkd(base.value(), 2);
    `checkd(other.unused(), 5);
    `checkd(library_process::imported_sum(11), 48);
    `checkd(library_process::imported_sum(31), 108);
    library_process::imported_task_sum(11, task_value);
    `checkd(task_value, 46);
    library_process::imported_task_sum(31, task_value);
    `checkd(task_value, 86);
    link = new;
    fork
      link.start();
      begin
        #2;
        link.machine.activate(link.activate_state);
      end
    join
    `checkd(link.sent, 1);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
