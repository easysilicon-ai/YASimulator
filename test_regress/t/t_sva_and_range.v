// DESCRIPTION: Verilator: SVA and operands with ranged cycle delays
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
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
  bit clk = 0;
  bit req = 0;
  bit gnt0 = 0;
  bit gnt1 = 0;
  bit gnt2 = 0;
  int hits = 0;

  sequence seq;
    @(posedge clk) ((req ##[1:3] gnt0) and (req ##[1:4] gnt1)) ##0 gnt2;
  endsequence

  c_range_and: cover sequence (seq) hits++;

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  initial begin
    // The left operand reaches an early ranged endpoint before the right operand.
    req = 1;
    tick();
    req = 0;
    tick();
    gnt0 = 1;
    tick();
    gnt0 = 0;
    gnt1 = 1;
    gnt2 = 1;
    tick();
    gnt1 = 0;
    gnt2 = 0;
    tick();

    // Exercise the symmetric case, with the right operand reaching its endpoint first.
    req = 1;
    tick();
    req = 0;
    gnt1 = 1;
    tick();
    gnt1 = 0;
    tick();
    gnt0 = 1;
    gnt2 = 1;
    tick();
    gnt0 = 0;
    gnt2 = 0;
    tick();

    `checkd(hits, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
