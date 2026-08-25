// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Interface members of queue/dynamic-array type written through a virtual
// interface (typical UVM BFM pattern) need value-change triggers; the
// trigger comparison uses the queue != operator.

`timescale 1ns / 1ps

interface BFM_IF;
  bit [7:0] fifo[$];
  bit [7:0] arr[];

  task push(bit [7:0] d);
    fifo.push_back(d);
  endtask

  task push_arr(bit [7:0] d);
    arr = new[arr.size() + 1](arr);
    arr[arr.size() - 1] = d;
  endtask
endinterface

class Driver;
  virtual BFM_IF vif;
  function new(virtual BFM_IF vif);
    this.vif = vif;
  endfunction
  task drive(bit [7:0] d);
    vif.push(d);
    vif.push_arr(d);
  endtask
endclass

module t_virtual_interface_member_trigger_queue ();
  BFM_IF intf ();
  virtual BFM_IF vif;
  Driver drv;

  initial begin
    #1ns;
    vif = intf;
    drv = new(vif);
    drv.drive(8'h5a);
    drv.drive(8'ha7);
    #1ns;
    if (intf.fifo.size() != 2) $stop;
    if (intf.fifo[0] !== 8'h5a || intf.fifo[1] !== 8'ha7) $stop;
    if (intf.arr.size() != 2) $stop;
    if (intf.arr[0] !== 8'h5a || intf.arr[1] !== 8'ha7) $stop;
    // Class-side read through the VIF observes the same contents
    if (drv.vif.fifo.size() != 2) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
