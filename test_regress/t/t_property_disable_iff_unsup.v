// DESCRIPTION: Verilator: Sampled disable iff cancellation semantics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Antmicro
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  timeunit 1ns;
  timeprecision 1ps;

  bit clk = 0;
  bit cancel = 0;
  bit between_clocks = 0;
  int cyc = 0;
  int passes = 0;
  int fails = 0;
  int between_passes = 0;
  int between_fails = 0;

  initial begin
    $assertvacuousoff(0);
    forever #1 clk = ~clk;
  end

  // The attempt started at cyc 1 is canceled when cancel is sampled high at
  // cyc 2. The attempt started at cyc 5 remains live and completes at cyc 7.
  assert property (@(negedge clk) disable iff ($sampled(cancel))
                   (cyc == 1 || cyc == 5) |-> s_eventually (cyc == 4 || cyc == 7))
    passes++;
  else fails++;

  // A pulse that starts and ends between two assertion clocks is never a
  // sampled true value. Treating $sampled(between_clocks) as an ordinary
  // asynchronous disable expression would incorrectly cancel this attempt.
  assert property (@(negedge clk) disable iff ($sampled(between_clocks))
                   (cyc == 3) |-> s_eventually (cyc == 5))
    between_passes++;
  else between_fails++;

  initial begin
    wait (cyc == 3);
    @(negedge clk);
    #250ps between_clocks = 1;
    #250ps between_clocks = 0;
  end

  always @(posedge clk) begin
    ++cyc;
    cancel = cyc == 2;
    if (cyc == 8) begin
      `checkd(passes, 1);
      `checkd(fails, 0);
      `checkd(between_passes, 1);
      `checkd(between_fails, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
