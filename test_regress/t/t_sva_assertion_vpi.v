// DESCRIPTION: Verilator: Assertion VPI static discovery
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

import "DPI-C" context function int mon_check();
import "DPI-C" context function int mon_control(input string fullname, input int operation);
import "DPI-C" context function int mon_kill_oldest(input string fullname);
import "DPI-C" context function int mon_callback_check(input int phase);
import "DPI-C" context function int mon_outcome_check();
import "DPI-C" context function int mon_step_check(input string fullname, input int successes,
                                                    input int failures);
import "DPI-C" context function int mon_step_control(input string fullname, input int delta,
                                                      input int enable);

class sva_vpi_class;
  static bit class_clk = 0;
  static bit class_value = 1;

  function void check();
    class_named: assert (1'b1);
  endfunction

  task check_temporal();
    class_concurrent: assert property (@(posedge class_clk) class_value);
  endtask
endclass

module sva_vpi_leaf;
  bit clk = 0;
  bit control_gate = 1;
  bit kill_done = 0;
  bit kill_clk = 0;
  bit kill_req = 0;
  int control_fails = 0;
  bit fixed_clk = 0;
  bit fixed_disable = 0;
  bit fixed_done = 0;
  bit fixed_req = 0;
  int fixed_fails = 0;
  int fixed_passes = 0;
  int kill_fails = 0;
  int kill_passes = 0;
  bit outcome_clk = 0;
  bit outcome_disable = 0;
  bit outcome_done = 0;
  bit outcome_req = 0;
  int outcome_fails = 0;
  int outcome_passes = 0;
  bit liveness_clk = 0;
  bit liveness_left = 0;
  bit liveness_right = 0;
  int liveness_fails = 0;
  int liveness_passes = 0;
  bit reset_clk = 0;
  bit reset_done = 0;
  bit reset_req = 0;
  int reset_fails = 0;
  int reset_passes = 0;
  bit reset_past_clk = 0;
  bit reset_past_sig = 0;
  int reset_past_fails = 0;
  int reset_past_passes = 0;
  bit step_clk = 0;
  bit step_done = 0;
  bit step_req = 0;
  int step_fails = 0;
  int step_passes = 0;
  int step_range_fails = 0;
  int step_range_passes = 0;
  always #1 clk = !clk;

  a_named: assert property (@(posedge clk) 1'b1);
  m_named: assume property (@(posedge clk) 1'b1);
  c_named: cover property (@(posedge clk) 1'b1);
  r_named: restrict property (@(posedge clk) 1'b1);
  control_named: assert property (@(posedge clk) control_gate) else control_fails++;
  fixed_outcome_named: assert property (@(posedge fixed_clk) disable iff (fixed_disable)
                                         fixed_req |-> ##2 fixed_done)
    fixed_passes++;
    else fixed_fails++;
  kill_named: assert property (@(posedge kill_clk) kill_req |-> ##2 kill_done)
    kill_passes++;
    else kill_fails++;
  reset_named: assert property (@(posedge reset_clk) reset_req |-> ##2 reset_done)
    reset_passes++;
    else reset_fails++;
  reset_past_named: assert property (@(posedge reset_past_clk) $past(reset_past_sig))
    reset_past_passes++;
    else reset_past_fails++;
  step_named: assert property (@(posedge step_clk) step_req |-> ##2 step_done)
    step_passes++;
    else step_fails++;
  property step_range_property;
    int saved;
    (step_req, saved = 1) |-> ##[1:2] (step_done && saved == 1);
  endproperty
  step_range_named: assert property (@(posedge step_clk) step_range_property)
    step_range_passes++;
    else step_range_fails++;

  property outcome_property;
    int saved;
    (outcome_req, saved = 1) |-> ##1 (outcome_done && saved == 1);
  endproperty
  outcome_named: assert property (@(posedge outcome_clk) disable iff (outcome_disable)
                                   outcome_property)
    outcome_passes++;
    else outcome_fails++;

  liveness_named: assert property (@(posedge liveness_clk)
                                   (s_eventually liveness_left)
                                   or (s_eventually liveness_right))
    liveness_passes++;
    else liveness_fails++;

  initial begin
    ia_named: assert (1'b1);
    im_named: assume (1'b1);
    ic_named: cover (1'b1);
  end
endmodule

module sva_vpi_metric_leaf;
  bit metric_clk = 0;
  bit metric_disable = 0;
  bit metric_gate = 0;
  int metric_fails = 0;
  int metric_passes = 0;

  metric_named: assert property (@(posedge metric_clk) disable iff (metric_disable) metric_gate)
    metric_passes++;
    else metric_fails++;
endmodule

module t;
  sva_vpi_leaf u_leaf ();
  sva_vpi_metric_leaf u_metric ();
  sva_vpi_class class_handle;

  initial begin
    // The C++ startup routine has already checked assertion discovery before the first eval.
    class_handle = new;
    class_handle.check();
    class_handle.check_temporal();
    #1;
    if (mon_check() != 0) $stop;
    u_metric.metric_gate = 1;
    #1 u_metric.metric_clk = 1;
    #1 u_metric.metric_clk = 0;
    u_metric.metric_gate = 0;
    #1 u_metric.metric_clk = 1;
    #1 u_metric.metric_clk = 0;
    u_metric.metric_disable = 1;
    #1 u_metric.metric_clk = 1;
    #1 u_metric.metric_clk = 0;
    if (mon_check() != 0) $stop;
    @(negedge u_leaf.clk);
    if (mon_control("t.u_leaf.control_named", 620) != 0) $stop;
    u_leaf.control_gate = 0;
    @(negedge u_leaf.clk);
    if (u_leaf.control_fails != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 621) != 0) $stop;
    @(negedge u_leaf.clk);
    if (u_leaf.control_fails != 1) $stop;
    u_leaf.kill_req = 0;
    #1 u_leaf.kill_clk = 1;
    #1 u_leaf.kill_clk = 0;
    u_leaf.kill_req = 1;
    if (mon_step_control("t.u_leaf.kill_named", 1, 1) != 0) $stop;
    #1 u_leaf.kill_clk = 1;
    #1 u_leaf.kill_clk = 0;
    #1 u_leaf.kill_clk = 1;
    #1 u_leaf.kill_clk = 0;
    u_leaf.kill_req = 0;
    if (mon_kill_oldest("t.u_leaf.kill_named") != 0) $stop;
    if (mon_step_check("t.u_leaf.kill_named", 2, 0) != 0) $stop;
    u_leaf.kill_done = 1;
    repeat (3) begin
      #1 u_leaf.kill_clk = 1;
      #1 u_leaf.kill_clk = 0;
    end
    if (u_leaf.kill_fails != 0 || u_leaf.kill_passes != 5) $stop;
    if (mon_callback_check(0) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 620) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 621) != 0) $stop;
    if (mon_callback_check(1) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 645) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 646) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 634) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 633) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 636) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 635) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 638) != 0) $stop;
    if (mon_control("t.u_leaf.control_named", 637) != 0) $stop;
    if (mon_callback_check(2) != 0) $stop;

    u_leaf.reset_req = 0;
    #1 u_leaf.reset_clk = 1;
    #1 u_leaf.reset_clk = 0;
    u_leaf.reset_req = 1;
    if (mon_step_control("t.u_leaf.reset_named", 1, 1) != 0) $stop;
    repeat (2) begin
      #1 u_leaf.reset_clk = 1;
      #1 u_leaf.reset_clk = 0;
    end
    u_leaf.reset_req = 0;
    if (mon_control("t.u_leaf.reset_named", 622) != 0) $stop;
    if (mon_step_check("t.u_leaf.reset_named", 2, 0) != 0) $stop;
    u_leaf.reset_done = 1;
    repeat (2) begin
      #1 u_leaf.reset_clk = 1;
      #1 u_leaf.reset_clk = 0;
    end
    u_leaf.reset_req = 1;
    #1 u_leaf.reset_clk = 1;
    #1 u_leaf.reset_clk = 0;
    u_leaf.reset_req = 0;
    repeat (2) begin
      #1 u_leaf.reset_clk = 1;
      #1 u_leaf.reset_clk = 0;
    end
    if (u_leaf.reset_fails != 0 || u_leaf.reset_passes != 6) $stop;

    u_leaf.reset_past_sig = 1;
    #1 u_leaf.reset_past_clk = 1;
    #1 u_leaf.reset_past_clk = 0;
    #1 u_leaf.reset_past_clk = 1;
    #1 u_leaf.reset_past_clk = 0;
    if (u_leaf.reset_past_fails != 1 || u_leaf.reset_past_passes != 1) $stop;
    if (mon_control("t.u_leaf.reset_past_named", 622) != 0) $stop;
    #1 u_leaf.reset_past_clk = 1;
    #1 u_leaf.reset_past_clk = 0;
    #1 u_leaf.reset_past_clk = 1;
    #1 u_leaf.reset_past_clk = 0;
    if (u_leaf.reset_past_fails != 2 || u_leaf.reset_past_passes != 2) $stop;
    if (mon_callback_check(3) != 0) $stop;

    u_leaf.step_req = 1;
    if (mon_step_control("t.u_leaf.step_named", 1, 1) != 0) $stop;
    #1 u_leaf.step_clk = 1;
    #1 u_leaf.step_clk = 0;
    #1 u_leaf.step_clk = 1;
    #1 u_leaf.step_clk = 0;
    u_leaf.step_done = 1;
    #1 u_leaf.step_clk = 1;
    #1 u_leaf.step_clk = 0;
    u_leaf.step_done = 0;
    if (mon_step_control("t.u_leaf.step_named", 1, 1) != 0) $stop;
    #1 u_leaf.step_clk = 1;
    #1 u_leaf.step_clk = 0;
    #1 u_leaf.step_clk = 1;
    #1 u_leaf.step_clk = 0;
    u_leaf.step_req = 0;
    #1 u_leaf.step_clk = 1;
    #1 u_leaf.step_clk = 0;
    u_leaf.step_req = 1;
    if (mon_step_control("t.u_leaf.step_named", 1, 1) != 0) $stop;
    if (mon_step_control("t.u_leaf.step_named", 1, 0) != 0) $stop;
    #1 u_leaf.step_clk = 1;
    #1 u_leaf.step_clk = 0;
    repeat (2) begin
      #1 u_leaf.step_clk = 1;
      #1 u_leaf.step_clk = 0;
    end
    u_leaf.step_req = 0;
    if (mon_step_check("t.u_leaf.step_named", 5, 1) != 0) $stop;

    u_leaf.fixed_req = 0;
    #1 u_leaf.fixed_clk = 1;
    #1 u_leaf.fixed_clk = 0;
    u_leaf.fixed_req = 1;
    #1 u_leaf.fixed_clk = 1;
    #1 u_leaf.fixed_clk = 0;
    #1 u_leaf.fixed_clk = 1;
    #1 u_leaf.fixed_clk = 0;
    u_leaf.fixed_req = 0;
    u_leaf.fixed_done = 1;
    #1 u_leaf.fixed_clk = 1;
    #1 u_leaf.fixed_clk = 0;
    u_leaf.fixed_done = 0;
    #1 u_leaf.fixed_clk = 1;
    #1 u_leaf.fixed_clk = 0;
    u_leaf.fixed_req = 1;
    if (mon_step_control("t.u_leaf.fixed_outcome_named", 1, 1) != 0) $stop;
    #1 u_leaf.fixed_clk = 1;
    #1 u_leaf.fixed_clk = 0;
    u_leaf.fixed_req = 0;
    u_leaf.fixed_disable = 1;
    #1 u_leaf.fixed_clk = 1;
    #1 u_leaf.fixed_clk = 0;
    if (u_leaf.fixed_passes != 4 || u_leaf.fixed_fails != 1) $stop;
    if (mon_step_check("t.u_leaf.fixed_outcome_named", 1, 0) != 0) $stop;

    u_leaf.outcome_req = 0;
    #1 u_leaf.outcome_clk = 1;
    #1 u_leaf.outcome_clk = 0;
    u_leaf.outcome_req = 1;
    #1 u_leaf.outcome_clk = 1;
    #1 u_leaf.outcome_clk = 0;
    u_leaf.outcome_done = 1;
    #1 u_leaf.outcome_clk = 1;
    #1 u_leaf.outcome_clk = 0;
    u_leaf.outcome_req = 0;
    u_leaf.outcome_done = 0;
    #1 u_leaf.outcome_clk = 1;
    #1 u_leaf.outcome_clk = 0;
    u_leaf.outcome_disable = 1;
    #1 u_leaf.outcome_clk = 1;
    #1 u_leaf.outcome_clk = 0;
    if (u_leaf.outcome_passes != 3 || u_leaf.outcome_fails != 1) $stop;

    #1 u_leaf.liveness_clk = 1;
    #1 u_leaf.liveness_clk = 0;
    u_leaf.liveness_left = 1;
    #1 u_leaf.liveness_clk = 1;
    #1 u_leaf.liveness_clk = 0;
    u_leaf.liveness_left = 0;
    #1 u_leaf.liveness_clk = 1;
    #1 u_leaf.liveness_clk = 0;
    if (u_leaf.liveness_passes != 2 || u_leaf.liveness_fails != 0) $stop;
    if (mon_outcome_check() != 0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
