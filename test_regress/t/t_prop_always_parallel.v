// DESCRIPTION: Verilator: Bounded always with finite within and intersect sequences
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
  bit gate = 0;
  bit inner_start = 0;
  bit inner_end = 0;
  bit outer_start = 0;
  bit outer_end = 0;
  bit left_start = 0;
  bit left_end = 0;
  bit right_start = 0;
  bit right_end = 0;
  int current = 0;
  int initializer_calls = 0;
  int within_passes = 0;
  int within_failures = 0;
  int intersect_passes = 0;
  int intersect_failures = 0;
  int implication_within_passes = 0;
  int implication_within_failures = 0;
  int implication_intersect_passes = 0;
  int implication_intersect_failures = 0;

  initial forever #1 clk = ~clk;
  initial $assertvacuousoff;

  function automatic int capture_initializer(input int value);
    initializer_calls++;
    return value;
  endfunction

  property p_always_within(local input int expected);
    int origin = capture_initializer(expected);
    int inner_saved;
    int outer_saved;
    disable iff (cancel)
        always [0:1]
            (((inner_start, inner_saved = current)
              ##1 (inner_end && current == inner_saved + 10 && origin == expected)) within
             ((outer_start, outer_saved = current)
              ##2 (outer_end && current == outer_saved + 20 && origin == expected)));
  endproperty

  property p_always_intersect(local input int expected);
    int origin = capture_initializer(expected);
    int left_saved;
    int right_saved;
    disable iff (cancel)
        always [0:1]
            (((left_start, left_saved = current)
              ##[1:2] (left_end && current == left_saved + 20 && origin == expected)) intersect
             ((right_start, right_saved = current)
              ##2 (right_end && current == right_saved + 20 && origin == expected)));
  endproperty

  property p_always_implication_within;
    disable iff (cancel)
        always [0:1]
            (gate |-> ((inner_start ##1 inner_end) within (outer_start ##2 outer_end)));
  endproperty

  property p_always_implication_intersect;
    disable iff (cancel)
        always [0:1]
            (gate |->
             ((left_start ##[1:2] left_end) intersect (right_start ##2 right_end)));
  endproperty

  task automatic arm_within(input int expected);
    assert property (@(posedge clk) p_always_within(expected)) begin
      within_passes++;
      $display("ALWAYS_WITHIN_PASS");
    end else begin
      within_failures++;
      $display("ALWAYS_WITHIN_FAIL");
    end
  endtask

  task automatic arm_intersect(input int expected);
    assert property (@(posedge clk) p_always_intersect(expected)) begin
      intersect_passes++;
      $display("ALWAYS_INTERSECT_PASS");
    end else begin
      intersect_failures++;
      $display("ALWAYS_INTERSECT_FAIL");
    end
  endtask

  task automatic arm_implication_within;
    assert property (@(posedge clk) p_always_implication_within) begin
      implication_within_passes++;
      $display("ALWAYS_IMPLICATION_WITHIN_PASS");
    end else begin
      implication_within_failures++;
      $display("ALWAYS_IMPLICATION_WITHIN_FAIL");
    end
  endtask

  task automatic arm_implication_intersect;
    assert property (@(posedge clk) p_always_implication_intersect) begin
      implication_intersect_passes++;
      $display("ALWAYS_IMPLICATION_INTERSECT_PASS");
    end else begin
      implication_intersect_failures++;
      $display("ALWAYS_IMPLICATION_INTERSECT_FAIL");
    end
  endtask

  task automatic clear_inputs;
    gate = 0;
    inner_start = 0;
    inner_end = 0;
    outer_start = 0;
    outer_end = 0;
    left_start = 0;
    left_end = 0;
    right_start = 0;
    right_end = 0;
    current = 0;
  endtask

  initial begin
    #0.1;

    // The same inner sequence occupies the late placement in offset 0 and the early placement
    // in offset 1. Each window and placement retains independent inner/outer captures.
    outer_start = 1;
    current = 10;
    arm_within(101);
    @(negedge clk);
    inner_start = 1;
    outer_start = 1;
    current = 20;
    @(negedge clk);
    inner_start = 0;
    inner_end = 1;
    outer_start = 0;
    outer_end = 1;
    current = 30;
    @(negedge clk);
    inner_end = 0;
    outer_end = 1;
    current = 40;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // The outer sequence completes without any inner placement, so the bounded always fails
    // once and cancels its still-live sibling window.
    outer_start = 1;
    current = 50;
    arm_within(202);
    @(negedge clk);
    outer_start = 1;
    current = 60;
    @(negedge clk);
    outer_start = 0;
    outer_end = 1;
    current = 70;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // Asynchronous disable cancels every placement and window without publishing an outcome.
    inner_start = 1;
    outer_start = 1;
    current = 80;
    arm_within(303);
    @(negedge clk);
    clear_inputs();
    #0.2 cancel = 1;
    #0.2 cancel = 0;
    repeat (3) @(negedge clk);

    // The ranged left operand and fixed right operand meet at offset 2 in both bounded windows.
    left_start = 1;
    right_start = 1;
    current = 10;
    arm_intersect(404);
    @(negedge clk);
    left_start = 1;
    right_start = 1;
    current = 20;
    @(negedge clk);
    left_start = 0;
    left_end = 1;
    right_start = 0;
    right_end = 1;
    current = 30;
    @(negedge clk);
    left_end = 1;
    right_end = 1;
    current = 40;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // The left operand matches only at offset 1 while the right matches at offset 2. With no
    // common endpoint, offset 0 rejects the entire bounded always exactly once.
    left_start = 1;
    right_start = 1;
    current = 50;
    arm_intersect(505);
    @(negedge clk);
    left_start = 1;
    left_end = 1;
    right_start = 1;
    current = 60;
    @(negedge clk);
    left_start = 0;
    left_end = 0;
    right_start = 0;
    right_end = 1;
    current = 70;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // Asynchronous disable cancels all endpoint pairs and sibling windows without an outcome.
    left_start = 1;
    right_start = 1;
    current = 80;
    arm_intersect(606);
    @(negedge clk);
    clear_inputs();
    #0.2 cancel = 1;
    #0.2 cancel = 0;
    repeat (3) @(negedge clk);

    // One implication child finds an inner placement; the other window child is vacuous.
    gate = 1;
    inner_start = 1;
    outer_start = 1;
    arm_implication_within();
    @(negedge clk);
    gate = 0;
    inner_start = 0;
    inner_end = 1;
    outer_start = 0;
    @(negedge clk);
    inner_end = 0;
    outer_end = 1;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // A matched implication whose outer sequence contains no inner match rejects once.
    gate = 1;
    outer_start = 1;
    arm_implication_within();
    @(negedge clk);
    gate = 0;
    outer_start = 0;
    @(negedge clk);
    outer_end = 1;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // One implication child reaches a common intersect endpoint; its sibling is vacuous.
    gate = 1;
    left_start = 1;
    right_start = 1;
    arm_implication_intersect();
    @(negedge clk);
    gate = 0;
    left_start = 0;
    right_start = 0;
    @(negedge clk);
    left_end = 1;
    right_end = 1;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // Mismatched operand endpoints reject the implication child and outer bounded always once.
    gate = 1;
    left_start = 1;
    right_start = 1;
    arm_implication_intersect();
    @(negedge clk);
    gate = 0;
    left_start = 0;
    left_end = 1;
    right_start = 0;
    @(negedge clk);
    left_end = 0;
    right_end = 1;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    `checkd(initializer_calls, 6);
    `checkd(within_passes, 1);
    `checkd(within_failures, 1);
    `checkd(intersect_passes, 1);
    `checkd(intersect_failures, 1);
    `checkd(implication_within_passes, 1);
    `checkd(implication_within_failures, 1);
    `checkd(implication_intersect_passes, 1);
    `checkd(implication_intersect_failures, 1);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
