// DESCRIPTION: Verilator: Repeatedly lower short-circuit four-state wait operands
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface WaitLink(input bit clk);
  logic valid = 1;
  logic ready = 0;
  clocking cb @(posedge clk);
    default input #1ps;
    input valid, ready;
  endclocking
endinterface

class Waiter;
  virtual WaitLink link;
  task wait_idle();
    wait(link.cb.valid === 1'b0
         && (link.cb.ready === 1'b0 || link.cb.ready === 1'b1));
  endtask
endclass

module t;
  bit clk = 0;
  always #5 clk = ~clk;
  WaitLink link(clk);
  Waiter waiter;
  bit finished = 0;

  initial begin
    waiter = new;
    waiter.link = link;
    fork
      begin
        waiter.wait_idle();
        finished = 1;
      end
      begin
        #6;
        `checkh(finished, 0);
        link.valid = 0;
        link.ready = 1'bx;
        #10;
        `checkh(finished, 0);
        link.ready = 1;
        #10;
        `checkh(finished, 1);
      end
    join
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
