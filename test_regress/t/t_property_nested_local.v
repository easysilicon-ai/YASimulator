// DESCRIPTION: Verilator: nested named property with attempt-local storage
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
  bit stateful_cancel = 1;
  bit stateful_trigger = 0;
  int stateful_value = 0;
  int stateful_wrapper_init_calls = 0;
  int stateful_mid_init_calls = 0;
  int stateful_init_calls = 0;
  int stateful_passes = 0;
  int stateful_fails = 0;
  bit sequence_cancel = 1;
  bit sequence_trigger = 0;
  int sequence_value = 0;
  int sequence_wrapper_init_calls = 0;
  int sequence_init_calls = 0;
  int sequence_passes = 0;
  int sequence_fails = 0;
  bit implication_cancel = 1;
  bit implication_trigger = 0;
  bit implication_vacuous = 0;
  int implication_value = 0;
  int implication_init_calls = 0;
  int implication_passes = 0;
  int implication_fails = 0;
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

  function automatic int capture_stateful_initializer();
    stateful_init_calls++;
    return stateful_value;
  endfunction

  function automatic int capture_stateful_wrapper_initializer();
    stateful_wrapper_init_calls++;
    return stateful_value;
  endfunction

  function automatic int capture_stateful_mid_initializer();
    stateful_mid_init_calls++;
    return stateful_value;
  endfunction

  property p_stateful_leaf(local input int captured);
    int saved = capture_stateful_initializer();
    int matched;
    (1'b1, matched = captured) ##2
        stateful_value == saved + 2 && matched == saved;
  endproperty

  property p_stateful_mid;
    int forwarded = capture_stateful_mid_initializer();
    p_stateful_leaf(forwarded);
  endproperty

  property p_stateful_wrapper(bit reset);
    int forwarded = capture_stateful_wrapper_initializer();
    disable iff (reset) p_stateful_mid;
  endproperty

  function automatic int capture_sequence_initializer();
    sequence_init_calls++;
    return sequence_value;
  endfunction

  function automatic int capture_sequence_wrapper_initializer();
    sequence_wrapper_init_calls++;
    return sequence_value;
  endfunction

  sequence s_stateful(local input int captured);
    int saved = capture_sequence_initializer();
    int matched;
    (1'b1, matched = captured) ##2
        sequence_value == saved + 2 && matched == saved;
  endsequence

  property p_sequence_wrapper(bit reset);
    int forwarded = capture_sequence_wrapper_initializer();
    disable iff (reset) s_stateful(forwarded);
  endproperty

  function automatic int capture_implication_initializer();
    implication_init_calls++;
    return implication_value + implication_vacuous;
  endfunction

  property p_implication_leaf(local input int captured);
    int saved;
    (1'b1, saved = captured) ##2 implication_value == saved + 2;
  endproperty

  property p_implication_wrapper(bit reset);
    int initial_value = capture_implication_initializer();
    int forwarded;
    disable iff (reset)
        (initial_value == implication_value, forwarded = initial_value) |->
            p_implication_leaf(forwarded);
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

  nested_stateful_assert:
  assert property (@(posedge clk)
                   stateful_trigger |-> p_stateful_wrapper(stateful_cancel)) begin
    stateful_passes++;
    $display("STATEFUL_PASS");
  end else begin
    stateful_fails++;
    $display("STATEFUL_BAD");
  end

  nested_sequence_assert:
  assert property (@(posedge clk)
                   sequence_trigger |-> p_sequence_wrapper(sequence_cancel)) begin
    sequence_passes++;
    $display("SEQUENCE_PASS");
  end else begin
    sequence_fails++;
    $display("SEQUENCE_BAD");
  end

  nested_implication_assert:
  assert property (@(posedge clk)
                   implication_trigger |-> p_implication_wrapper(implication_cancel)) begin
    implication_passes++;
    $display("IMPLICATION_PASS");
  end else begin
    implication_fails++;
    $display("IMPLICATION_FAIL");
  end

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

    // The disabled wrapper, middle wrapper, and stateful leaf each own automatic storage. Two
    // adjacent starts preserve different values through all three call sites and execute every
    // declaration initializer once per activation. A later active attempt is canceled between
    // clocks; an attempt presented while already disabled must execute no initializer.
    @(negedge clk);
    stateful_cancel = 0;
    stateful_trigger = 1;
    stateful_value = 110;
    @(negedge clk);
    stateful_value = 120;
    @(negedge clk);
    stateful_trigger = 0;
    stateful_value = 112;
    @(negedge clk);
    stateful_value = 122;
    @(negedge clk);
    stateful_trigger = 1;
    stateful_value = 130;
    @(negedge clk);
    stateful_trigger = 0;
    stateful_cancel = 1;
    #0.2;
    stateful_value = 132;
    @(negedge clk);
    stateful_trigger = 1;
    stateful_value = 140;
    @(negedge clk);
    stateful_trigger = 0;
    stateful_cancel = 0;

    // A named sequence under the disabled wrapper uses the same activation-owned storage
    // contract. The wrapper local, sequence local input, declaration initializer, and match item
    // must all belong to one call and survive until its endpoint.
    @(negedge clk);
    sequence_cancel = 0;
    sequence_trigger = 1;
    sequence_value = 150;
    @(negedge clk);
    sequence_value = 160;
    @(negedge clk);
    sequence_trigger = 0;
    sequence_value = 152;
    @(negedge clk);
    sequence_value = 162;
    @(negedge clk);
    sequence_trigger = 1;
    sequence_value = 170;
    @(negedge clk);
    sequence_trigger = 0;
    sequence_cancel = 1;
    #0.2;
    sequence_value = 172;
    @(negedge clk);
    sequence_trigger = 1;
    sequence_value = 180;
    @(negedge clk);
    sequence_trigger = 0;
    sequence_cancel = 0;

    // A nested property's fixed implication starts its child at the matched antecedent endpoint.
    // Adjacent activations retain separate initializer, match-item, and leaf-local values. Also
    // check one ordinary rejection, one vacuous inner antecedent, one asynchronous cancellation,
    // and one initially-disabled activation that must suppress its initializer.
    @(negedge clk);
    implication_cancel = 0;
    implication_trigger = 1;
    implication_value = 210;
    @(negedge clk);
    implication_value = 220;
    @(negedge clk);
    implication_trigger = 0;
    implication_value = 212;
    @(negedge clk);
    implication_value = 222;
    @(negedge clk);
    implication_trigger = 1;
    implication_value = 230;
    @(negedge clk);
    implication_trigger = 0;
    implication_value = 231;
    @(negedge clk);
    implication_value = 231;
    @(negedge clk);
    implication_trigger = 1;
    implication_vacuous = 1;
    implication_value = 235;
    @(negedge clk);
    implication_trigger = 0;
    implication_vacuous = 0;
    @(negedge clk);
    implication_trigger = 1;
    implication_value = 240;
    @(negedge clk);
    implication_trigger = 0;
    implication_cancel = 1;
    #0.2;
    implication_value = 242;
    @(negedge clk);
    implication_trigger = 1;
    implication_value = 250;
    @(negedge clk);
    implication_trigger = 0;
    implication_cancel = 0;

    // Leave one explicit strong and weak nested sequence pending at EOS.
    @(negedge clk);
    strength_trigger = 1;
    @(negedge clk);
    strength_trigger = 0;

    repeat (2) @(negedge clk);
    if (init_calls != 1) $fatal(1, "initializer count=%0d expected=1", init_calls);
    `checkd(stateful_wrapper_init_calls, 3);
    `checkd(stateful_mid_init_calls, 3);
    `checkd(stateful_init_calls, 3);
    `checkd(stateful_passes, 2);
    `checkd(stateful_fails, 0);
    `checkd(sequence_wrapper_init_calls, 3);
    `checkd(sequence_init_calls, 3);
    `checkd(sequence_passes, 2);
    `checkd(sequence_fails, 0);
    `checkd(implication_init_calls, 5);
    `checkd(implication_passes, 2);
    `checkd(implication_fails, 1);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
