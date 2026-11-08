// DESCRIPTION: Verilator: Four-state intra-assignment timing stays atomic
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps
// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface DelayLink(input bit clk);
  logic [6:0] value = 'x;
  clocking cb @(posedge clk);
    output #0.1 value;
  endclocking
endinterface

class ClockDriver;
  virtual DelayLink link;
  task drive();
    @(link.cb);
    link.cb.value <= 7'b10z0x11;
  endtask
endclass

class Box;
  logic [64:0] value;
endclass

module t;
  logic [6:0] source = 7'b10x1z01;
  logic [6:0] target = 'x;
  logic [6:0] nonblocking_target = 'x;
  logic [6:0] array_source[2];
  logic [6:0] array_target[2];
  bit clk = 0;
  always #5 clk = ~clk;
  DelayLink link(clk);
  ClockDriver driver;
  Box box;
  realtime start_time;
  initial begin
    fork
      begin
        #0.05;
        source = '1;
      end
    join_none
    target = #0.1 source;
    `checkh(($realtime == 0.1), 1);
    `checkh(target, 7'b10x1z01);
    `checkh(source, 7'b1111111);
    source = 7'b1z0x101;
    nonblocking_target <= #0.1 source;
    source = '0;
    #0.11;
    `checkh(nonblocking_target, 7'b1z0x101);
    array_source = '{7'b10x1z01, 7'b0z1x011};
    start_time = $realtime;
    array_target = #0.1 array_source;
    `checkh(($realtime < start_time + 0.11), 1);
    `checkh(array_target[0], 7'b10x1z01);
    `checkh(array_target[1], 7'b0z1x011);
    box = new;
    start_time = $realtime;
    box.value = #0.1 65'h1zx123456789abcde;
    `checkh(($realtime < start_time + 0.11), 1);
    `checkh(box.value, 65'h1zx123456789abcde);
    source = 7'b0zx1101;
    target = @(posedge clk) source;
    `checkh(($realtime == 5.0), 1);
    `checkh(target, 7'b0zx1101);
    driver = new;
    driver.link = link;
    driver.drive();
    #0.11;
    `checkh(link.value, 7'b10z0x11);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
