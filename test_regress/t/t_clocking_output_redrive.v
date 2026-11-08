// DESCRIPTION: Verilator: Explicit clocking writes repeat unchanged output values
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface RedriveLink(input bit clk);
  logic req = 0;
  clocking cb @(posedge clk);
    default output #0.1;
    output req;
  endclocking
endinterface

class Redriver;
  virtual RedriveLink link;
  int receiver_calls = 0;
  int value_calls = 0;
  function virtual RedriveLink get_link();
    ++receiver_calls;
    return link;
  endfunction
  function logic get_value(logic value);
    ++value_calls;
    return value;
  endfunction
  task drive(logic value);
    @(link.cb);
    get_link().cb.req <= get_value(value);
    repeat (2) @(link.cb);
  endtask
endclass

module t;
  bit clk = 0;
  always #5 clk = ~clk;
  RedriveLink first(clk);
  RedriveLink second(clk);
  RedriveLink future_first(clk);
  RedriveLink future_second(clk);
  virtual RedriveLink future_link;
  Redriver driver;
  logic zero_signal = 0;
  logic cycle_signal = 0;
  logic [6:0] array_signal[1:0] = '{0, 0};
  logic concat_a = 0;
  logic concat_b = 0;
  int cycle_value_calls = 0;

  clocking zero_cb @(posedge clk);
    default output #0;
    output zero_signal, concat_a, concat_b;
  endclocking
  clocking alternate_cb @(posedge clk);
    default output #0;
    output zero_signal;
  endclocking
  default clocking future_cb @(posedge clk);
    default output #0;
    output cycle_signal, array_signal;
  endclocking

  function logic cycle_value();
    ++cycle_value_calls;
    return 1;
  endfunction

  initial begin
    driver = new;
    driver.link = first;
    fork
      begin
        driver.drive(1);
        #1;
        `checkh(first.req, 1);
        first.req = 0;
        repeat (2) @(first.cb);
        #1;
        `checkh(first.req, 0);
        driver.drive(1);
        #1;
        `checkh(first.req, 1);
        `checkh(second.req, 0);
        driver.link = second;
        driver.drive(1);
        #1;
        `checkh(first.req, 1);
        `checkh(second.req, 1);
        first.req = 0;
        driver.link = first;
        driver.drive(1);
        #1;
        `checkh(first.req, 1);
        `checkh(driver.receiver_calls, 4);
        `checkh(driver.value_calls, 4);
`ifdef FOURSTATE
        driver.drive(1'bx);
        #1;
        `checkh(first.req, 1'bx);
        first.req = 0;
        repeat (2) @(first.cb);
        #1;
        `checkh(first.req, 0);
        driver.drive(1'bx);
        #1;
        `checkh(first.req, 1'bx);
        `checkh(driver.receiver_calls, 6);
        `checkh(driver.value_calls, 6);
        driver.drive(1'bz);
        #1;
        `checkh(first.req, 1'bz);
        first.req = 0;
        driver.drive(1'bz);
        #1;
        `checkh(first.req, 1'bz);
        `checkh(driver.receiver_calls, 8);
        `checkh(driver.value_calls, 8);
`endif
      end
      begin
        @(zero_cb);
        zero_cb.zero_signal <= 1;
        #0.001;
        `checkh(zero_signal, 1);
        @(alternate_cb);
        alternate_cb.zero_signal <= 0;
        #0.001;
        `checkh(zero_signal, 0);
        repeat (2) @(zero_cb);
        #0.001;
        `checkh(zero_signal, 0);
        zero_cb.zero_signal <= 1;
        @(zero_cb);
        #0.001;
        `checkh(zero_signal, 1);
        {zero_cb.concat_a, zero_cb.concat_b} <= 2'b11;
        @(zero_cb);
        #0.001;
        `checkh(concat_a, 1);
        `checkh(concat_b, 1);
        concat_a = 0;
        concat_b = 0;
        {zero_cb.concat_a, zero_cb.concat_b} <= 2'b11;
        @(zero_cb);
        #0.001;
        `checkh(concat_a, 1);
        `checkh(concat_b, 1);
        #1;
        zero_signal = 0;
        repeat (2) @(zero_cb);
        #0.001;
        `checkh(zero_signal, 0);
        zero_cb.zero_signal <= 1;
        #1;
        `checkh(zero_signal, 0);
        @(zero_cb);
        #0.001;
        `checkh(zero_signal, 1);
        #1;
        zero_signal = 0;
        @(zero_cb);
        zero_cb.zero_signal <= 1;
        #0.001;
        `checkh(zero_signal, 1);
      end
      begin
        @(future_cb);
        future_cb.cycle_signal <= 1;
        #0.001;
        `checkh(cycle_signal, 1);
        #1;
        cycle_signal = 0;
        future_cb.cycle_signal <= ##2 cycle_value();
        `checkh(cycle_value_calls, 1);
        @(future_cb);
        #0.001;
        `checkh(cycle_signal, 0);
        @(future_cb);
        #0.001;
        `checkh(cycle_signal, 1);
        `checkh(cycle_value_calls, 1);
        future_link = future_first;
        future_link.cb.req <= ##2 cycle_value();
        future_link = future_second;
        @(future_cb);
        #1;
        `checkh(future_first.req, 0);
        `checkh(future_second.req, 0);
        @(future_cb);
        #1;
        `checkh(future_first.req, 1);
        `checkh(future_second.req, 0);
        `checkh(cycle_value_calls, 2);
      end
      begin
        @(future_cb);
        future_cb.array_signal <= '{7'h41, 7'h25};
        #0.001;
        `checkh(array_signal[1], 7'h41);
        `checkh(array_signal[0], 7'h25);
        array_signal = '{0, 0};
        repeat (2) @(future_cb);
        #0.001;
        `checkh(array_signal[1], 0);
        `checkh(array_signal[0], 0);
        future_cb.array_signal <= '{7'h41, 7'h25};
        @(future_cb);
        #0.001;
        `checkh(array_signal[1], 7'h41);
        `checkh(array_signal[0], 7'h25);
      end
    join
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
