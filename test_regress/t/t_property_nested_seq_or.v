// DESCRIPTION: Verilator: Sequence-or antecedent in a disabled named property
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
  bit cancel = 0;
  bit left_start = 0;
  bit left_end = 0;
  bit right_start = 0;
  bit right_end = 0;
  int current = 0;
  int initializer_calls = 0;
  int passes = 0;
  int failures = 0;
  int direct_passes = 0;
  int direct_failures = 0;
  int named_passes = 0;
  int named_failures = 0;
  int ranged_initializer_calls = 0;
  int ranged_passes = 0;
  int ranged_failures = 0;
  int named_ranged_passes = 0;
  int named_ranged_failures = 0;
  int repeated_passes = 0;
  int repeated_failures = 0;

  initial forever #1 clk = ~clk;

  function automatic int capture_initializer(input int value);
    initializer_calls++;
    return value;
  endfunction

  function automatic int capture_ranged_initializer(input int value);
    ranged_initializer_calls++;
    return value;
  endfunction

  property p_sequence_or(local input int expected);
    int saved = capture_initializer(expected);
    int endpoint_value;
    disable iff (cancel)
        ((left_start ##1 (left_end, endpoint_value = current)) or
         (right_start ##2 (right_end, endpoint_value = current))) |->
            ##1 current == endpoint_value + 1 && saved == expected;
  endproperty

  sequence s_left;
    left_start ##1 left_end;
  endsequence

  sequence s_right;
    right_start ##2 right_end;
  endsequence

  sequence s_ranged;
    left_start ##[1:2] left_end;
  endsequence

  property p_named_sequence_or;
    disable iff (cancel) (s_left or s_right) |-> ##1 current != 0;
  endproperty

  property p_ranged_sequence_or(local input int expected);
    int saved = capture_ranged_initializer(expected);
    int endpoint_value;
    disable iff (cancel)
        ((left_start ##[1:2] (left_end, endpoint_value = current)) or
         (right_start ##3 (right_end, endpoint_value = current))) |->
            ##1 current == endpoint_value + 1 && saved == expected;
  endproperty

  property p_named_ranged_or;
    disable iff (cancel) (s_ranged or s_right) |-> ##1 current != 0;
  endproperty

  property p_repeated_or;
    disable iff (cancel)
        ((left_start[*2] ##1 left_end) or (right_start ##3 right_end)) |->
            ##1 current != 0;
  endproperty

  task automatic arm(input int expected);
    assert property (@(posedge clk) 1'b1 |-> p_sequence_or(expected)) begin
      passes++;
      $display("SEQ_OR_PASS current=%0d", current);
    end else begin
      failures++;
      $display("SEQ_OR_FAIL current=%0d", current);
    end
  endtask

  task automatic arm_direct(input int expected);
    assert property (@(posedge clk) p_sequence_or(expected)) begin
      direct_passes++;
      $display("DIRECT_SEQ_OR_PASS current=%0d", current);
    end else begin
      direct_failures++;
      $display("DIRECT_SEQ_OR_FAIL current=%0d", current);
    end
  endtask

  task automatic arm_named;
    assert property (@(posedge clk) 1'b1 |-> p_named_sequence_or) begin
      named_passes++;
      $display("NAMED_SEQ_OR_PASS current=%0d", current);
    end else begin
      named_failures++;
      $display("NAMED_SEQ_OR_FAIL current=%0d", current);
    end
  endtask

  task automatic arm_ranged(input int expected);
    assert property (@(posedge clk) 1'b1 |-> p_ranged_sequence_or(expected)) begin
      ranged_passes++;
      $display("RANGED_SEQ_OR_PASS current=%0d", current);
    end else begin
      ranged_failures++;
      $display("RANGED_SEQ_OR_FAIL current=%0d", current);
    end
  endtask

  task automatic arm_named_ranged;
    assert property (@(posedge clk) 1'b1 |-> p_named_ranged_or) begin
      named_ranged_passes++;
      $display("NAMED_RANGED_OR_PASS current=%0d", current);
    end else begin
      named_ranged_failures++;
      $display("NAMED_RANGED_OR_FAIL current=%0d", current);
    end
  endtask

  task automatic arm_repeated;
    assert property (@(posedge clk) 1'b1 |-> p_repeated_or) begin
      repeated_passes++;
      $display("REPEATED_OR_PASS current=%0d", current);
    end else begin
      repeated_failures++;
      $display("REPEATED_OR_FAIL current=%0d", current);
    end
  endtask

  task automatic wait_ticks(input int count);
    repeat (count) @(negedge clk);
  endtask

  task automatic clear_sequence;
    left_start = 0;
    left_end = 0;
    right_start = 0;
    right_end = 0;
  endtask

  initial begin
    $assertvacuousoff;

    // Both branches match at different endpoints. The later branch writes its private
    // endpoint value on the same tick that the earlier consequence reads its own value.
    // Both consequences must pass, without one branch overwriting the other's payload.
    left_start = 1;
    right_start = 1;
    current = 100;
    arm(100);
    @(negedge clk);
    left_end = 1;
    current = 11;
    @(negedge clk);
    left_end = 0;
    right_end = 1;
    current = 12;
    @(negedge clk);
    right_end = 0;
    current = 13;
    @(negedge clk);
    clear_sequence();

    // The same endpoint pattern produces one pass and one failure. Collapsing the two
    // sequence-or endpoints into one Boolean result would lose an action.
    left_start = 1;
    right_start = 1;
    current = 200;
    arm(200);
    @(negedge clk);
    left_end = 1;
    current = 21;
    @(negedge clk);
    left_end = 0;
    right_end = 1;
    current = 22;
    @(negedge clk);
    right_end = 0;
    current = 99;
    @(negedge clk);
    clear_sequence();

    // Complete branch exhaustion is a vacuous implication success and therefore does not
    // execute an action while vacuous pass actions are disabled.
    left_start = 1;
    right_start = 1;
    current = 300;
    arm(300);
    wait_ticks(4);
    clear_sequence();

    // An asynchronous disable after the first endpoint kills its delayed consequence and
    // the still-running sibling branch. An initially disabled activation also suppresses
    // property-local initialization.
    left_start = 1;
    right_start = 1;
    current = 400;
    arm(400);
    @(negedge clk);
    left_end = 1;
    current = 41;
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;
    clear_sequence();
    wait_ticks(2);
    cancel = 1;
    arm(500);
    @(negedge clk);
    cancel = 0;
    wait_ticks(3);

    // A direct named-property instance uses the same independently disabled activation.
    // Exercise each sequence-or branch separately to prove both call paths are live.
    left_start = 1;
    current = 600;
    arm_direct(600);
    @(negedge clk);
    left_end = 1;
    current = 61;
    @(negedge clk);
    left_end = 0;
    current = 62;
    @(negedge clk);
    clear_sequence();

    right_start = 1;
    current = 700;
    arm_direct(700);
    @(negedge clk);
    current = 70;
    @(negedge clk);
    right_end = 1;
    current = 71;
    @(negedge clk);
    right_end = 0;
    current = 72;
    @(negedge clk);
    clear_sequence();

    // Named sequence operands must be analyzed transitively before the property call is
    // classified. Both declaration bodies retain their independent endpoints after inlining.
    left_start = 1;
    right_start = 1;
    current = 750;
    arm_named();
    @(negedge clk);
    left_end = 1;
    current = 75;
    @(negedge clk);
    left_end = 0;
    right_end = 1;
    current = 76;
    @(negedge clk);
    right_end = 0;
    current = 77;
    @(negedge clk);
    clear_sequence();

    // A finite range inside one sequence-or branch publishes every candidate endpoint. The
    // fixed sibling branch contributes its own later endpoint; all three payload frames remain
    // independent while their consequences overlap on adjacent ticks.
    left_start = 1;
    right_start = 1;
    current = 900;
    arm_ranged(900);
    @(negedge clk);
    left_end = 1;
    current = 31;
    @(negedge clk);
    current = 32;
    @(negedge clk);
    left_end = 0;
    right_end = 1;
    current = 33;
    @(negedge clk);
    right_end = 0;
    current = 34;
    @(negedge clk);
    clear_sequence();

    // One ranged endpoint passes while the fixed branch fails. The false second range
    // candidate must neither erase the earlier match nor fabricate a rejection action.
    left_start = 1;
    right_start = 1;
    current = 1000;
    arm_ranged(1000);
    @(negedge clk);
    left_end = 1;
    current = 41;
    @(negedge clk);
    left_end = 0;
    current = 42;
    @(negedge clk);
    right_end = 1;
    current = 43;
    @(negedge clk);
    right_end = 0;
    current = 99;
    @(negedge clk);
    clear_sequence();

    // Exhaustion is vacuous. Cancellation after the lower range endpoint kills its pending
    // consequence and all later range/fixed branches. Initial disable suppresses initialization.
    left_start = 1;
    right_start = 1;
    current = 1100;
    arm_ranged(1100);
    wait_ticks(5);
    clear_sequence();
    left_start = 1;
    right_start = 1;
    current = 1200;
    arm_ranged(1200);
    @(negedge clk);
    left_end = 1;
    current = 51;
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;
    clear_sequence();
    wait_ticks(3);
    cancel = 1;
    arm_ranged(1300);
    @(negedge clk);
    cancel = 0;
    wait_ticks(4);

    // The same finite endpoint expansion is discovered through named sequence declarations.
    // Two range endpoints and the fixed named sibling must all reach their consequences.
    left_start = 1;
    right_start = 1;
    current = 1400;
    arm_named_ranged();
    @(negedge clk);
    left_end = 1;
    current = 141;
    @(negedge clk);
    right_end = 1;
    current = 142;
    @(negedge clk);
    left_end = 0;
    right_end = 0;
    current = 143;
    @(negedge clk);
    clear_sequence();

    // A bounded consecutive repetition is another finite endpoint-expanded OR leaf. It shares
    // the same branch producer instead of falling back to a set-valued repetition state.
    left_start = 1;
    right_start = 1;
    current = 1500;
    arm_repeated();
    @(negedge clk);
    current = 151;
    @(negedge clk);
    left_start = 0;
    left_end = 1;
    current = 152;
    @(negedge clk);
    left_end = 0;
    right_end = 1;
    current = 153;
    @(negedge clk);
    right_end = 0;
    current = 154;
    @(negedge clk);
    clear_sequence();

    // Assertion kill owns the whole nested activation, including a consequence which has
    // already left its producer branch. Re-enabling assertions must not revive either branch.
    left_start = 1;
    right_start = 1;
    current = 800;
    arm(800);
    @(negedge clk);
    left_end = 1;
    current = 81;
    @(negedge clk);
    $assertkill;
    clear_sequence();
    current = 82;
    wait_ticks(2);
    $asserton;
    wait_ticks(2);

    `checkd(initializer_calls, 7);
    `checkd(passes, 3);
    `checkd(failures, 1);
    `checkd(direct_passes, 2);
    `checkd(direct_failures, 0);
    `checkd(named_passes, 2);
    `checkd(named_failures, 0);
    `checkd(ranged_initializer_calls, 4);
    `checkd(ranged_passes, 4);
    `checkd(ranged_failures, 1);
    `checkd(named_ranged_passes, 3);
    `checkd(named_ranged_failures, 0);
    `checkd(repeated_passes, 2);
    `checkd(repeated_failures, 0);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
