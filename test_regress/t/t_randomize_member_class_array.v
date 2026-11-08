// DESCRIPTION: Verilator: Random members of an array reached through a sub-object
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class Item;
  rand bit [7:0] value;
endclass

class Config;
  rand Item items[];
  rand Item queued[$];
  rand Item fixed_items[3:1];
  function new;
    items = new[2];
    foreach (items[i]) items[i] = new;
    repeat (2) begin
      Item item;
      item = new;
      queued.push_back(item);
    end
    foreach (fixed_items[i]) fixed_items[i] = new;
  endfunction
endclass

class System;
  rand Config cfg;
  rand Config other;
  rand bit [7:0] selected;
  constraint c {
    selected inside {[1:20]};
    foreach (cfg.items[i]) cfg.items[i].value == selected + 8'(i);
    foreach (cfg.queued[i]) cfg.queued[i].value == selected + 8'(i) + 8'd20;
    foreach (cfg.fixed_items[i]) cfg.fixed_items[i].value == selected + 8'(i) + 8'd40;
    foreach (other.items[i]) other.items[i].value == selected + 8'(i) + 8'd60;
  }
  function new;
    cfg = new;
    other = new;
  endfunction
endclass

module t;
  initial begin
    System obj;
    obj = new;
    repeat (12) begin
      int result;
      result = obj.randomize();
      `checkd(result, 1);
      foreach (obj.cfg.items[i])
        `checkd(obj.cfg.items[i].value, obj.selected + 8'(i));
      foreach (obj.cfg.queued[i])
        `checkd(obj.cfg.queued[i].value, obj.selected + 8'(i) + 8'd20);
      foreach (obj.cfg.fixed_items[i])
        `checkd(obj.cfg.fixed_items[i].value, obj.selected + 8'(i) + 8'd40);
      foreach (obj.other.items[i])
        `checkd(obj.other.items[i].value, obj.selected + 8'(i) + 8'd60);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
