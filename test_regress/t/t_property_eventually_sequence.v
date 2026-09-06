// DESCRIPTION: Verilator: direct eventually property with a delayed sequence operand
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  bit enable = 0;
  bit target = 0;

  initial forever #1 clk = ~clk;

  // IEEE 1800-2023 16.12.13: the eventually operand may be a sequence.  Enable
  // exactly two assertion-clock evaluations.  The first attempt matches target
  // through the delayed candidate; the second is canceled before EOS.
  assert property (@(posedge clk) disable iff (!enable) s_eventually ##1 target)
    $display("STRONG_PASS");
  else $display("STRONG_BAD");

  assert property (@(posedge clk) disable iff (!enable) eventually [0:$] ##1 target)
    $display("WEAK_PASS");
  else $display("WEAK_BAD");

  cover property (@(posedge clk) disable iff (!enable) s_eventually ##1 target)
    $display("COVER_HIT");

  initial begin
    // The first posedge occurs disabled.  Start one attempt at time 3, then
    // allow it to observe target one assertion clock later at time 5.
    @(negedge clk);
    enable = 1;
    target = 1;
    repeat (2) @(posedge clk);

    // Cancel the attempts newly started at the second enabled posedge.  A
    // cancellation must not publish a pass, failure, or cover endpoint.
    @(negedge clk);
    enable = 0;
    repeat (2) @(posedge clk);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
