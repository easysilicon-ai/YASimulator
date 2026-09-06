// DESCRIPTION: Verilator: Unbounded sequence-or in a disabled named property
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

  initial forever #1 clk = ~clk;

  function automatic int capture_initializer(input int value);
    initializer_calls++;
    return value;
  endfunction

  property p_unbounded_or(local input int expected);
    int saved = capture_initializer(expected);
    int endpoint_value;
    disable iff (cancel)
        ((left_start ##[1:$] (left_end, endpoint_value = current)) or
         (right_start ##2 (right_end, endpoint_value = current))) |->
            ##1 current == endpoint_value + 1 && saved == expected;
  endproperty

  task automatic arm(input int expected);
    assert property (@(posedge clk) 1'b1 |-> p_unbounded_or(expected)) begin
      passes++;
      $display("UNBOUNDED_OR_PASS current=%0d", current);
    end else begin
      failures++;
      $display("UNBOUNDED_OR_FAIL current=%0d", current);
    end
  endtask

  task automatic arm_direct(input int expected);
    assert property (@(posedge clk) p_unbounded_or(expected)) begin
      direct_passes++;
      $display("DIRECT_UNBOUNDED_OR_PASS current=%0d", current);
    end else begin
      direct_failures++;
      $display("DIRECT_UNBOUNDED_OR_FAIL current=%0d", current);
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

  task automatic cancel_active;
    cancel = 1;
    #0.2;
    cancel = 0;
    clear_sequence();
  endtask

  initial begin
    $assertvacuousoff;

    // The unbounded branch contributes endpoints on two adjacent ticks. On the second tick,
    // the fixed sibling also matches while the first consequence reads its private payload.
    // All three consequences must pass, including both tied endpoints.
    left_start = 1;
    right_start = 1;
    current = 100;
    arm(100);
    @(negedge clk);
    left_end = 1;
    current = 11;
    @(negedge clk);
    right_end = 1;
    current = 12;
    @(negedge clk);
    left_end = 0;
    right_end = 0;
    current = 13;
    @(negedge clk);
    cancel_active();
    wait_ticks(2);

    // One unbounded endpoint passes and the fixed sibling fails. The still-open producer is
    // canceled only after both completed endpoint outcomes have been delivered.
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
    cancel_active();
    wait_ticks(2);

    // No endpoint followed by cancellation is not an outcome. Likewise, cancellation after
    // an unbounded endpoint but before its ##1 consequence suppresses that child.
    left_start = 1;
    right_start = 1;
    current = 300;
    arm(300);
    wait_ticks(3);
    cancel_active();
    wait_ticks(2);
    left_start = 1;
    right_start = 1;
    current = 400;
    arm(400);
    @(negedge clk);
    left_end = 1;
    current = 41;
    @(negedge clk);
    cancel_active();
    wait_ticks(2);

    // An initially disabled activation runs neither its initializer nor any sequence branch.
    cancel = 1;
    arm(500);
    @(negedge clk);
    cancel = 0;
    wait_ticks(3);

    // Direct property-instance use shares the same open producer and payload ownership.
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
    cancel_active();
    wait_ticks(2);

    // Assertion kill terminates the producer and a pending child. Re-enabling assertions
    // cannot revive either process.
    left_start = 1;
    right_start = 1;
    current = 700;
    arm(700);
    @(negedge clk);
    left_end = 1;
    current = 71;
    @(negedge clk);
    $assertkill;
    clear_sequence();
    current = 72;
    wait_ticks(2);
    $asserton;
    wait_ticks(2);

    // Leave one producer open at EOS after its finite sibling exhausts. A weak unbounded
    // antecedent has no aggregate endpoint outcome, so it must not fabricate an action.
    left_start = 1;
    right_start = 1;
    current = 800;
    arm(800);
    wait_ticks(3);
    clear_sequence();

    `checkd(initializer_calls, 7);
    `checkd(passes, 4);
    `checkd(failures, 1);
    `checkd(direct_passes, 1);
    `checkd(direct_failures, 0);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
