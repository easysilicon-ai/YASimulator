// DESCRIPTION: Verilator: Property and/or with eventually and until operands
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
    input clk
);

  int cyc = 0;
  int or_wait_pass = 0;
  int or_wait_fail = 0;
  int or_short_pass = 0;
  int or_short_fail = 0;
  int and_short_pass = 0;
  int and_short_fail = 0;
  int and_wait_pass = 0;
  int and_wait_fail = 0;

  task automatic arm_or_wait;
    a_or_wait: assert property (
        @(posedge clk) (s_eventually [1:2] 1'b1) or 1'b0)
      or_wait_pass++;
    else
      or_wait_fail++;
  endtask

  task automatic arm_or_short;
    a_or_short: assert property (
        @(posedge clk) (s_eventually [1:2] 1'b0) or 1'b1)
      or_short_pass++;
    else
      or_short_fail++;
  endtask

  task automatic arm_and_short;
    a_and_short: assert property (
        @(posedge clk) (1'b1 s_until 1'b0) and 1'b0)
      and_short_pass++;
    else
      and_short_fail++;
  endtask

  task automatic arm_and_wait;
    a_and_wait: assert property (
        @(posedge clk) (s_eventually [1:2] 1'b1) and (1'b1 s_until 1'b1))
      and_wait_pass++;
    else
      and_wait_fail++;
  endtask

  initial begin
    arm_or_wait();
    arm_or_short();
    arm_and_short();
    arm_and_wait();
  end

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 5) begin
      `checkd(or_wait_pass, 1);
      `checkd(or_wait_fail, 0);
      `checkd(or_short_pass, 1);
      `checkd(or_short_fail, 0);
      `checkd(and_short_pass, 0);
      `checkd(and_short_fail, 1);
      `checkd(and_wait_pass, 1);
      `checkd(and_wait_fail, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end

endmodule
