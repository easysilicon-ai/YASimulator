// DESCRIPTION: Verilator: bounded always with a temporal property operand
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  timeunit 1ns;
  timeprecision 1ps;

  bit clk = 0;
  bit cancel = 0;
  bit trigger = 0;
  bit hold = 1;
  bit done = 0;
  bit eos_trigger = 0;
  bit direct_enable = 0;
  bit event_trigger = 0;
  bit event_done = 0;
  bit next_trigger = 0;
  bit next_done = 0;

  initial forever #1 clk = ~clk;

  // IEEE 1800-2023 16.12.11: every tick in the bounded always window starts an
  // independent evaluation of the temporal operand.  One root completes when
  // both weak-until operands see done; a later root rejects when hold drops.
  assert property (@(posedge clk) disable iff (cancel)
                   trigger |-> always [0:1] (hold until done))
    $display("TEMP_PASS");
  else $display("TEMP_FAIL");

  cover property (@(posedge clk) disable iff (cancel)
                  trigger |-> always [0:1] (hold until done))
    $display("TEMP_COVER");

  // Exercise the direct PropSpec path as well as the implication-consequent
  // path above.  Only one root is enabled, and its temporal operand resolves
  // immediately because done is sampled high.
  assert property (@(posedge clk) disable iff (!direct_enable)
                   always [0:0] (hold until done))
    $display("DIRECT_PASS");
  else $display("DIRECT_BAD");

  cover property (@(posedge clk) disable iff (!direct_enable)
                  always [0:0] (hold until done))
    $display("DIRECT_COVER");

  assert property (@(posedge clk)
                   event_trigger |-> always [0:1] (eventually [0:$] event_done))
    $display("EVENT_PASS");
  else $display("EVENT_BAD");

  cover property (@(posedge clk)
                  event_trigger |-> always [0:1] (eventually [0:$] event_done))
    $display("EVENT_COVER");

  assert property (@(posedge clk)
                   next_trigger |-> always [0:1] (nexttime[1] next_done))
    $display("NEXT_PASS");
  else $display("NEXT_BAD");

  cover property (@(posedge clk)
                  next_trigger |-> always [0:1] (nexttime[1] next_done))
    $display("NEXT_COVER");

  // At EOS, a weak outer window containing weak-until operands succeeds.  The
  // strong outer form rejects because its complete bounded window did not exist.
  assert property (@(posedge clk) eos_trigger |-> always [0:1] (hold until done))
    $display("WEAK_EOS_PASS");
  else $display("WEAK_EOS_BAD");

  assert property (@(posedge clk) eos_trigger |-> s_always [0:1] (hold until done))
    $display("STRONG_EOS_BAD");
  else $display("STRONG_EOS_FAIL");

  initial begin
    $assertvacuousoff;

    // Enable exactly one direct bounded-always root and complete it immediately.
    @(negedge clk);
    direct_enable = 1;
    done = 1;
    @(negedge clk);
    direct_enable = 0;
    done = 0;

    // Root 1: the offset-0 and offset-1 operands complete together.
    @(negedge clk);
    trigger = 1;
    @(negedge clk);
    trigger = 0;
    done = 1;

    // Root 2: hold becomes false before either operand sees done.
    @(negedge clk);
    trigger = 1;
    done = 0;
    @(negedge clk);
    trigger = 0;
    hold = 0;

    // Root 3: an asynchronous pulse between clocks cancels the whole window.
    @(negedge clk);
    trigger = 1;
    hold = 1;
    @(negedge clk);
    trigger = 0;
    cancel = 1;
    #0.2;
    cancel = 0;

    // Eventually branches resolve on the same tick, but remain distinct attempts.
    @(negedge clk);
    event_trigger = 1;
    @(negedge clk);
    event_trigger = 0;
    event_done = 1;

    // The second offset's nexttime operand finishes one tick after the first.
    @(negedge clk);
    next_trigger = 1;
    @(negedge clk);
    next_trigger = 0;
    next_done = 1;
    @(negedge clk);

    // Start weak and strong EOS roots on the last assertion clock.
    @(negedge clk);
    eos_trigger = 1;
    @(negedge clk);
    eos_trigger = 0;
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
