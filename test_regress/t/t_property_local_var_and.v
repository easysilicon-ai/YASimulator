// DESCRIPTION: Verilator: Property-local payload across sequence conjunction
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  int cyc = 0;
  int pass_hits = 0;
  int cover_hits = 0;
  int unexpected_fails = 0;
  int immediate_fails = 0;
  int delayed_fails = 0;
  int static_immediate_fails = 0;
  int static_delayed_fails = 0;
  time immediate_fail_time = 0;
  time delayed_fail_time = 0;
  time static_immediate_fail_time = 0;
  time static_delayed_fail_time = 0;

  always #1 clk = !clk;
  always @(posedge clk) cyc <= cyc + 1;

  property captured_and;
    int saved;
    @(posedge clk) ((cyc inside {[1:3]}), saved = cyc) |->
        ((cyc == saved) and ##1 (cyc == saved + 1));
  endproperty

  assert property (captured_and) pass_hits++;
  else unexpected_fails++;
  cover property (captured_and) cover_hits++;

  // A same-cycle rejection must not wait for the two-cycle peer to finish.
  property captured_and_immediate_fail;
    int saved;
    @(posedge clk) ((cyc == 5), saved = cyc) |->
        (((saved == cyc) && 1'b0) and ##2 1'b1);
  endproperty
  assert property (captured_and_immediate_fail);
  else begin
    immediate_fails++;
    immediate_fail_time = $time;
  end

  // Likewise, a rejection after one tick must not wait for the three-tick peer.
  property captured_and_delayed_fail;
    int saved;
    @(posedge clk) ((cyc == 7), saved = cyc) |->
        ((1'b1 ##3 (cyc == saved + 3)) and ##1 1'b0);
  endproperty
  assert property (captured_and_delayed_fail);
  else begin
    delayed_fails++;
    delayed_fail_time = $time;
  end

  // The same endpoint rules apply without payload.  These used to be lost by the static NFA
  // done-latch when its single-cycle operand rejected.
  assert property (@(posedge clk) (cyc == 9) |-> (1'b0 and ##2 1'b1));
  else begin
    static_immediate_fails++;
    static_immediate_fail_time = $time;
  end

  assert property (@(posedge clk) (cyc == 10) |->
                   ((1'b1 ##3 1'b1) and ##1 1'b0));
  else begin
    static_delayed_fails++;
    static_delayed_fail_time = $time;
  end

  initial $assertvacuousoff;

  always @(negedge clk) begin
    if (cyc == 15) begin
      if (pass_hits != 3 || cover_hits != 3 || unexpected_fails != 0
          || immediate_fails != 1 || immediate_fail_time != 11 || delayed_fails != 1
          || delayed_fail_time != 17 || static_immediate_fails != 1
          || static_immediate_fail_time != 19 || static_delayed_fails != 1
          || static_delayed_fail_time != 23) begin
        $error("and: pass=%0d cover=%0d unexpected=%0d dyn=%0d@%0t/%0d@%0t static=%0d@%0t/%0d@%0t",
               pass_hits, cover_hits, unexpected_fails, immediate_fails, immediate_fail_time,
               delayed_fails, delayed_fail_time, static_immediate_fails,
               static_immediate_fail_time, static_delayed_fails, static_delayed_fail_time);
        $stop;
      end
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
