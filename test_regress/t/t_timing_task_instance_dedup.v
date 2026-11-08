// DESCRIPTION: Verilator: Deduplicate timed task bodies across module instances
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

module worker;  /* verilator no_inline_module */
  logic clk = 1'b0;
  logic [64:0] captured = '0;
  logic [64:0] result = '0;

  always #1 clk = ~clk;

  task wait_tick;
    @(posedge clk);
  endtask

  task wait_tock;
    @(negedge clk);
  endtask

  task capture_payload;
    captured = pair.payload;
  endtask

  always @(pair.capture) capture_payload();

  task run;
    repeat (4) begin
      wait_tick();
      result = {result[63:0], result[64]} ^ pair.payload;
      result = (result & 65'h1_5555_5555_5555_5555)
               | (~result & 65'h0_aaaa_aaaa_aaaa_aaaa);
      wait_tock();
      result = {result[63:0], result[64]} ^ pair.payload;
    end
  endtask

  initial run();
endmodule

module pair;  /* verilator no_inline_module */
  logic capture = 1'b0;
  logic [64:0] payload = '0;
  worker worker_i ();
endmodule

module t;
  pair pair0 ();
  pair pair1 ();
  pair pair2 ();
  pair pair3 ();
  pair pair4 ();
  pair pair5 ();
  pair pair6 ();
  pair pair7 ();

  initial begin
    pair0.payload = 65'd1;
    pair1.payload = 65'd2;
    pair2.payload = 65'd3;
    pair3.payload = 65'd4;
    pair4.payload = 65'd5;
    pair5.payload = 65'd6;
    pair6.payload = 65'd7;
    pair7.payload = 65'd8;
    #1;
    pair0.capture = 1'b1;
    pair7.capture = 1'b1;
    #1;
    `checkh(pair0.worker_i.captured, 65'd1);
    `checkh(pair7.worker_i.captured, 65'd8);
    #9;
    `checkh(pair0.worker_i.result == pair7.worker_i.result, 1'b0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
