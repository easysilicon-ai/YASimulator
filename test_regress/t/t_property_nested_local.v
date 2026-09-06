// DESCRIPTION: Verilator: nested named property with attempt-local storage
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  timeunit 1ns;
  timeprecision 1ps;

  bit clk = 0;
  bit cancel = 1;
  bit trigger = 0;
  int value = 0;
  bit formal_trigger = 0;
  int formal_value = 0;
  bit init_cancel = 1;
  bit init_trigger = 0;
  int init_value = 0;
  int init_calls = 0;
  bit forward_trigger = 0;
  int forward_value = 0;
  bit strength_trigger = 0;
  bit strength_done = 0;

  initial forever #1 clk = ~clk;

  property p_capture(bit reset, int current);
    int saved;
    disable iff (reset) (1'b1, saved = current) ##2 current == saved + 2;
  endproperty

  property p_local_formal(bit reset, local input int captured);
    disable iff (reset) 1'b1 ##2 formal_value == captured + 2;
  endproperty

  function automatic int capture_initializer();
    init_calls++;
    return init_value;
  endfunction

  property p_initializer(bit reset);
    int saved = capture_initializer();
    disable iff (reset) 1'b1 ##2 init_value == saved + 2;
  endproperty

  property p_leaf(int expected);
    1'b1 ##2 forward_value == expected + 2;
  endproperty

  property p_forward(bit reset, local input int captured);
    disable iff (reset) p_leaf(captured);
  endproperty

  property p_strong(bit reset);
    disable iff (reset) strong(1'b1 ##3 strength_done);
  endproperty

  property p_weak(bit reset);
    disable iff (reset) weak(1'b1 ##3 strength_done);
  endproperty

  // IEEE 1800-2023 16.10 and 16.12: every nested property activation owns an
  // independent copy of saved. Adjacent outer triggers therefore retain 10 and
  // 20 simultaneously instead of aliasing one module-level temporary.
  nested_local_assert:
  assert property (@(posedge clk) trigger |-> p_capture(cancel, value))
    $display("LOCAL_PASS");
  else $display("LOCAL_FAIL");

  nested_local_cover:
  cover property (@(posedge clk) trigger |-> p_capture(cancel, value))
    $display("LOCAL_COVER");

  nested_local_formal_assert:
  assert property (@(posedge clk)
                   formal_trigger |-> p_local_formal(cancel, formal_value))
    $display("FORMAL_PASS");
  else $display("FORMAL_BAD");

  nested_initializer_assert:
  assert property (@(posedge clk)
                   init_trigger |-> p_initializer(init_cancel))
    $display("INIT_PASS");
  else $display("INIT_BAD");

  nested_forward_assert:
  assert property (@(posedge clk)
                   forward_trigger |-> p_forward(cancel, forward_value))
    $display("FORWARD_PASS");
  else $display("FORWARD_BAD");

  nested_strong_assert:
  assert property (@(posedge clk) strength_trigger |-> p_strong(cancel))
    $display("STRONG_EOS_BAD");
  else $display("STRONG_EOS_FAIL");

  nested_weak_assert:
  assert property (@(posedge clk) strength_trigger |-> p_weak(cancel))
    $display("WEAK_EOS_PASS");
  else $display("WEAK_EOS_BAD");

  initial begin
    $assertvacuousoff;

    // Two adjacent attempts capture different values and both pass two clocks later.
    @(negedge clk);
    cancel = 0;
    trigger = 1;
    value = 10;
    @(negedge clk);
    value = 20;
    @(negedge clk);
    trigger = 0;
    value = 12;
    @(negedge clk);
    value = 22;

    // One ordinary failure proves that the nested body is still checked.
    @(negedge clk);
    trigger = 1;
    value = 30;
    @(negedge clk);
    trigger = 0;
    value = 31;
    @(negedge clk);
    value = 31;

    // A later activation is canceled asynchronously and publishes no outcome.
    @(negedge clk);
    trigger = 1;
    value = 40;
    @(negedge clk);
    trigger = 0;
    cancel = 1;
    #0.2;
    cancel = 0;
    value = 42;

    // A local input formal snapshots its actual separately for adjacent attempts.
    @(negedge clk);
    formal_trigger = 1;
    formal_value = 50;
    @(negedge clk);
    formal_value = 60;
    @(negedge clk);
    formal_trigger = 0;
    formal_value = 52;
    @(negedge clk);
    formal_value = 62;

    // A declaration initializer executes once for an active nested property. A
    // second activation starts while disabled and must execute neither the
    // initializer nor an assertion action.
    @(negedge clk);
    init_cancel = 0;
    init_trigger = 1;
    init_value = 70;
    @(negedge clk);
    init_trigger = 0;
    init_value = 71;
    @(negedge clk);
    init_value = 72;
    @(negedge clk);
    init_cancel = 1;
    init_trigger = 1;
    init_value = 80;
    @(negedge clk);
    init_trigger = 0;

    // A wrapper property forwards an attempt-local formal into a leaf property.
    // Adjacent activations must still preserve two independent captured values.
    @(negedge clk);
    forward_trigger = 1;
    forward_value = 90;
    @(negedge clk);
    forward_value = 100;
    @(negedge clk);
    forward_trigger = 0;
    forward_value = 92;
    @(negedge clk);
    forward_value = 102;

    // Leave one explicit strong and weak nested sequence pending at EOS.
    @(negedge clk);
    strength_trigger = 1;
    @(negedge clk);
    strength_trigger = 0;

    repeat (2) @(negedge clk);
    if (init_calls != 1) $fatal(1, "initializer count=%0d expected=1", init_calls);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
