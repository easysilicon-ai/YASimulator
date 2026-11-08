// DESCRIPTION: Verilator: Drive clocking outputs through returned virtual interfaces
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface Link(input bit clk);
  logic req = 0;
  clocking cb @(posedge clk);
    default input #0.1 output #0.1;
    output req;
  endclocking
endinterface

interface Parent(input bit clk);
  Link child(clk);
  function automatic virtual Link get_link();
    return child;
  endfunction
endinterface

class Driver;
  virtual Link link;
  task drive();
    @(link.cb);
    link.cb.req <= 1;
    repeat (2) @(link.cb);
  endtask
  task write_during_skew();
    @(link.cb);
    link.cb.req <= 0;
    #0.05;
    link.cb.req <= 1;
    repeat (2) @(link.cb);
  endtask
endclass

module t;
  bit clk = 0;
  always #5 clk = ~clk;
  Parent first(clk);
  Parent second(clk);
  Driver driver;
  initial begin
    driver = new;
    driver.link = first.get_link();
    driver.drive();
    #1;
    `checkh(first.child.req, 1);
    `checkh(second.child.req, 0);
    driver.link = second.get_link();
    driver.drive();
    #1;
    `checkh(first.child.req, 1);
    `checkh(second.child.req, 1);
    driver.link = first.get_link();
    driver.write_during_skew();
    #1;
    `checkh(first.child.req, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
