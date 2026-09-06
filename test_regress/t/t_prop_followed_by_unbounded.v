// DESCRIPTION: Verilator: Unbounded followed-by antecedent EOS behavior
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  bit cancel = 0;
  int cyc = 0;

  initial forever #1 clk = ~clk;

  // Two distinct outer starts leave two unbounded antecedent attempts pending. Followed-by is
  // nonvacuous, so each pending attempt executes the user failure action at end of simulation.
  a_pending: assert property (@(posedge clk)
                              (cyc inside {1, 2}) |->
                              ((1'b1 ##[1:$] 1'b0) #-# 1'b1))
  else $display("UNBOUNDED_FOLLOWED_EOS_FAIL");

  // The nonoverlapped form has the same pending-antecedent EOS obligation.
  a_nonoverlap: assert property (@(posedge clk)
                                 (cyc == 3) |->
                                 ((1'b1 ##[1:$] 1'b0) #=# 1'b1))
  else $display("UNBOUNDED_NONOVERLAP_EOS_FAIL");

  // Cancellation removes the live attempt from both the process registry and EOS accounting.
  a_cancel: assert property (@(posedge clk) disable iff (cancel)
                             (cyc == 1) |->
                             ((1'b1 ##[1:$] 1'b0) #-# 1'b1))
  else $display("UNBOUNDED_CANCEL_BAD");

  // Occurrence repetitions have an unbounded time search even with an exact count. Every
  // unfinished followed-by attempt is a nonvacuous failure at end of simulation.
  a_goto_pending: assert property (@(posedge clk)
                                   (cyc == 1) |-> ((1'b0[->1]) #-# 1'b1))
  else $display("GOTO_FOLLOWED_EOS_FAIL");

  a_goto_cancel: assert property (@(posedge clk) disable iff (cancel)
                                  (cyc == 1) |-> ((1'b0[->1]) #-# 1'b1))
  else $display("GOTO_CANCEL_BAD");

  a_noncons_pending: assert property (@(posedge clk)
                                      (cyc == 2) |-> ((1'b0[=1]) #=# 1'b1))
  else $display("NONCONS_FOLLOWED_EOS_FAIL");

  // A finite consecutive antecedent that has not reached its minimum is pending, rather than
  // rejected, when simulation ends between its required samples.
  a_cons_pending: assert property (@(posedge clk)
                                   (cyc == 4) |-> ((1'b1[*4]) #-# 1'b1))
  else $display("CONS_FOLLOWED_EOS_FAIL");

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 2) cancel = 1;
    if (cyc == 6) begin
      $display("*-* All Finished *-*");
      $finish;
    end
  end
endmodule
