// DESCRIPTION: Verilator: Bounded always with finite ranged, repeated, and parallel sequences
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
  bit a = 0;
  bit b = 0;
  bit left_start = 0;
  bit left_end = 0;
  bit right_start = 0;
  bit right_end = 0;
  int current = 0;
  int initializer_calls = 0;
  int passes = 0;
  int failures = 0;
  int repeat_passes = 0;
  int repeat_failures = 0;
  int or_passes = 0;
  int or_failures = 0;
  int implication_or_passes = 0;
  int implication_or_failures = 0;
  int and_passes = 0;
  int and_failures = 0;
  int implication_and_passes = 0;
  int implication_and_failures = 0;

  initial forever #1 clk = ~clk;
  initial $assertvacuousoff;

  function automatic int capture_initializer(input int value);
    initializer_calls++;
    return value;
  endfunction

  property p_always_range(local input int expected);
    int origin = capture_initializer(expected);
    int saved;
    disable iff (cancel)
        always [0:1]
            ((a, saved = current) ##[1:2]
             (b && current == saved + 10 && origin == expected));
  endproperty

  property p_always_exact_repeat(local input int expected);
    int origin = capture_initializer(expected);
    int saved;
    disable iff (cancel)
        always [0:1]
            ((a, saved = current)[*2]
             ##1 (b && current == saved + 10 && origin == expected));
  endproperty

  property p_always_sequence_or(local input int expected);
    int origin = capture_initializer(expected);
    int saved;
    disable iff (cancel)
        always [0:1]
            (((left_start, saved = current)[*2]
              ##1 (left_end && current == saved + 10 && origin == expected)) or
             ((right_start, saved = current)
              ##[1:2] (right_end && current == saved + 20 && origin == expected)));
  endproperty

  property p_always_implication_or;
    disable iff (cancel)
        always [0:1]
            (gate |-> ((left_start ##1 left_end) or (right_start ##2 right_end)));
  endproperty

  property p_always_sequence_and(local input int expected);
    int origin = capture_initializer(expected);
    int left_saved;
    int right_saved;
    disable iff (cancel)
        always [0:1]
            (((left_start, left_saved = current)
             ##1 (left_end && current == left_saved + 10 && origin == expected)) and
             ((right_start, right_saved = current)
              ##[1:2] (right_end && current == right_saved + 20 && origin == expected)));
  endproperty

  property p_always_implication_and;
    int origin = capture_initializer(1203);
    disable iff (cancel)
        always [0:1]
            ((gate && origin == 1203) |->
             ((left_start ##1 left_end) and (right_start ##2 right_end)));
  endproperty

  task automatic arm(input int expected);
    assert property (@(posedge clk) p_always_range(expected)) begin
      passes++;
      $display("ALWAYS_RANGE_PASS");
    end else begin
      failures++;
      $display("ALWAYS_RANGE_FAIL");
    end
  endtask

  task automatic arm_repeat(input int expected);
    assert property (@(posedge clk) p_always_exact_repeat(expected)) begin
      repeat_passes++;
      $display("ALWAYS_EXACT_REPEAT_PASS");
    end else begin
      repeat_failures++;
      $display("ALWAYS_EXACT_REPEAT_FAIL");
    end
  endtask

  task automatic arm_or(input int expected);
    assert property (@(posedge clk) p_always_sequence_or(expected)) begin
      or_passes++;
      $display("ALWAYS_SEQUENCE_OR_PASS");
    end else begin
      or_failures++;
      $display("ALWAYS_SEQUENCE_OR_FAIL");
    end
  endtask

  task automatic arm_implication_or;
    assert property (@(posedge clk) p_always_implication_or) begin
      implication_or_passes++;
      $display("ALWAYS_IMPLICATION_OR_PASS");
    end else begin
      implication_or_failures++;
      $display("ALWAYS_IMPLICATION_OR_FAIL");
    end
  endtask

  task automatic arm_and(input int expected);
    assert property (@(posedge clk) p_always_sequence_and(expected)) begin
      and_passes++;
      $display("ALWAYS_SEQUENCE_AND_PASS");
    end else begin
      and_failures++;
      $display("ALWAYS_SEQUENCE_AND_FAIL");
    end
  endtask

  task automatic arm_implication_and;
    assert property (@(posedge clk) p_always_implication_and) begin
      implication_and_passes++;
      $display("ALWAYS_IMPLICATION_AND_PASS");
    end else begin
      implication_and_failures++;
      $display("ALWAYS_IMPLICATION_AND_FAIL");
    end
  endtask

  task automatic clear_inputs;
    gate = 0;
    a = 0;
    b = 0;
    left_start = 0;
    left_end = 0;
    right_start = 0;
    right_end = 0;
    current = 0;
  endtask

  initial begin
    #0.1;

    // Offset 0 captures 10 and completes at the same tick that offset 1 captures 20. The two
    // bounded-always children must not share the property local. Offset 1 then completes with 30.
    a = 1;
    current = 10;
    arm(101);
    @(negedge clk);
    a = 1;
    b = 1;
    current = 20;
    @(negedge clk);
    a = 0;
    b = 1;
    current = 30;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // The offset-0 child exhausts both candidate endpoints, so the outer property fails once
    // and cancels the still-live offset-1 child.
    a = 1;
    current = 40;
    arm(202);
    @(negedge clk);
    a = 1;
    current = 50;
    @(negedge clk);
    a = 0;
    current = 60;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // Asynchronous disable cancels all ranged children without publishing an outer outcome.
    a = 1;
    current = 70;
    arm(303);
    @(negedge clk);
    a = 1;
    current = 80;
    #0.2 cancel = 1;
    #0.2 cancel = 0;
    clear_inputs();
    repeat (3) @(negedge clk);

    // Offset 0 starts a nonvacuous sequence-or consequence while offset 1 is vacuous. The
    // completed outer property is therefore a single nonvacuous pass.
    gate = 1;
    left_start = 1;
    arm_implication_or();
    @(negedge clk);
    gate = 0;
    left_start = 0;
    left_end = 1;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // A matched antecedent whose disjunction exhausts rejects the outer property once, even
    // though the neighboring offset succeeds vacuously in the same sampling interval.
    gate = 1;
    left_start = 1;
    arm_implication_or();
    @(negedge clk);
    gate = 0;
    left_start = 0;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // Exact repetition has one endpoint path, but it still needs a process-owned payload frame.
    // Offset 0 completes while offset 1 retains the value captured by its second repetition.
    a = 1;
    current = 10;
    arm_repeat(404);
    @(negedge clk);
    a = 1;
    current = 20;
    @(negedge clk);
    a = 1;
    b = 1;
    current = 30;
    @(negedge clk);
    a = 0;
    b = 1;
    current = 40;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // Rejection of the first child resolves the outer property once and cancels its sibling.
    a = 1;
    current = 50;
    arm_repeat(505);
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // Offset 0 completes through the exact-repeat left branch. Offset 1 starts the ranged right
    // branch while the left repetition updates its own capture. Branch and window payload frames
    // must remain independent and the outer property reports exactly once.
    left_start = 1;
    current = 10;
    arm_or(606);
    @(negedge clk);
    left_start = 1;
    right_start = 1;
    current = 20;
    @(negedge clk);
    left_start = 0;
    left_end = 1;
    right_start = 0;
    current = 30;
    @(negedge clk);
    right_end = 1;
    current = 40;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // Exhausting both branches of offset 0 rejects the outer property once and cancels the
    // offset-1 disjunction, even though that sibling has started its own left branch.
    left_start = 1;
    current = 50;
    arm_or(707);
    @(negedge clk);
    left_start = 1;
    current = 60;
    @(negedge clk);
    clear_inputs();
    repeat (3) @(negedge clk);

    // Asynchronous disable removes every suspended disjunction realization and window sibling
    // without publishing an outcome or allowing a later endpoint to revive the attempt.
    left_start = 1;
    right_start = 1;
    current = 70;
    arm_or(808);
    @(negedge clk);
    left_start = 0;
    right_start = 0;
    #0.2 cancel = 1;
    #0.2 cancel = 0;
    clear_inputs();
    repeat (3) @(negedge clk);

    // Both bounded-window children start independent sequence-and evaluations. Offset 0's right
    // branch completes when offset 1's left branch does; each branch and window must retain its
    // own capture, and the complete bounded always publishes exactly one success.
    left_start = 1;
    right_start = 1;
    current = 10;
    arm_and(909);
    @(negedge clk);
    left_start = 1;
    left_end = 1;
    right_start = 1;
    current = 20;
    @(negedge clk);
    left_start = 0;
    left_end = 1;
    right_start = 0;
    right_end = 1;
    current = 30;
    @(negedge clk);
    left_end = 0;
    right_end = 1;
    current = 40;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    // One failed operand rejects offset 0 and therefore the outer bounded always exactly once;
    // the still-live offset-1 parallel evaluation is cancelled with no second result.
    left_start = 1;
    right_start = 1;
    current = 50;
    arm_and(1001);
    @(negedge clk);
    left_start = 1;
    left_end = 1;
    right_start = 1;
    current = 60;
    @(negedge clk);
    clear_inputs();
    repeat (3) @(negedge clk);

    // Asynchronous disable cancels every parallel operand and window child without an outcome.
    left_start = 1;
    right_start = 1;
    current = 70;
    arm_and(1102);
    @(negedge clk);
    left_start = 0;
    right_start = 0;
    #0.2 cancel = 1;
    #0.2 cancel = 0;
    clear_inputs();
    repeat (3) @(negedge clk);

    // One nonvacuous implication child completes both parallel operands; the neighboring window
    // child succeeds vacuously, so the outer action remains one nonvacuous pass.
    gate = 1;
    left_start = 1;
    right_start = 1;
    arm_implication_and();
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

    // A matched antecedent whose right parallel operand exhausts fails the outer property once,
    // even though the sibling offset is vacuous.
    gate = 1;
    left_start = 1;
    right_start = 1;
    arm_implication_and();
    @(negedge clk);
    gate = 0;
    left_start = 0;
    left_end = 1;
    right_start = 0;
    @(negedge clk);
    clear_inputs();
    repeat (2) @(negedge clk);

    `checkd(initializer_calls, 13);
    `checkd(passes, 1);
    `checkd(failures, 1);
    `checkd(repeat_passes, 1);
    `checkd(repeat_failures, 1);
    `checkd(or_passes, 1);
    `checkd(or_failures, 1);
    `checkd(implication_or_passes, 1);
    `checkd(implication_or_failures, 1);
    `checkd(and_passes, 1);
    `checkd(and_failures, 1);
    `checkd(implication_and_passes, 1);
    `checkd(implication_and_failures, 1);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
