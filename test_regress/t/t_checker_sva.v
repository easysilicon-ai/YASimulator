// DESCRIPTION: Verilator: Complex SVA inside checker instances
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  $stop; \
end while (0)

module t;
  bit clk = 0;
  bit reset = 1;
  bit start_a = 0;
  bit start_b = 0;
  int data_a = 0;
  int data_b = 0;
  int passes_a = 0;
  int failures_a = 0;
  int covers_a = 0;
  int passes_b = 0;
  int failures_b = 0;
  int covers_b = 0;

  capture_checker check_a(clk, reset, start_a, data_a, passes_a, failures_a, covers_a);
  capture_checker check_b(clk, reset, start_b, data_b, passes_b, failures_b, covers_b);

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  initial begin
    $assertvacuousoff;
    tick();
    reset = 0;

    start_a = 1;
    data_a = 10;
    start_b = 1;
    data_b = 20;
    tick();

    start_a = 1;
    data_a = 11;
    start_b = 0;
    tick();

    start_a = 0;
    data_a = 12;
    data_b = 21;
    tick();

    // Default disable cancels this would-be start in both checker instances.
    reset = 1;
    start_a = 1;
    start_b = 1;
    tick();
    reset = 0;
    start_a = 0;
    start_b = 0;
    tick();

    `checkd(passes_a, 2);
    `checkd(failures_a, 0);
    `checkd(covers_a, 2);
    `checkd(passes_b, 1);
    `checkd(failures_b, 0);
    `checkd(covers_b, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule

checker capture_checker (
    input bit clk,
    input bit reset,
    input bit start,
    input int data,
    output int passes,
    output int failures,
    output int covers
);
  default clocking @(posedge clk); endclocking
  default disable iff reset;

  property p_capture;
    int saved;
    (start, saved = data) |-> ##[1:2] data == saved + 1;
  endproperty

  sequence s_capture;
    int saved;
    (start, saved = data) ##[1:2] data == saved + 1;
  endsequence

  a_capture: assert property (p_capture) passes++;
  else failures++;
  c_capture: cover property (s_capture) covers++;
endchecker
