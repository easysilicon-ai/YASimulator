// DESCRIPTION: Verilator: Continuous assignment into an interface read through a virtual handle
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

interface clock_if;
  logic clk;
endinterface

class Store #(type T = int);
  static T value;

  static function void set(T item);
    value = item;
  endfunction

  static function void get(output T item);
    item = value;
  endfunction
endclass

class Waiter;
  virtual clock_if vif;

  task wait_edges;
    Store#(virtual clock_if)::get(vif);
    repeat (2) @(vif.clk);
  endtask
endclass

module t;
  bit source_clk = 0;
  clock_if intf ();
  assign intf.clk = source_clk;

  always #1 source_clk = ~source_clk;

  initial begin
    automatic Waiter waiter = new;
    Store#(virtual clock_if)::set(intf);
    waiter.wait_edges();
    $write("*-* All Finished *-*\n");
    $finish;
  end

  initial begin
    #20;
    $display("%%Error: virtual interface did not observe continuous assignment");
    $stop;
  end
endmodule
