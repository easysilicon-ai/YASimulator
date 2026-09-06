// DESCRIPTION: Verilator: SVA nested property unbounded ranged antecedent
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
  bit endpoint = 0;
  bit outer_endpoint = 0;
  int current = 0;
  int initializer_calls = 0;
  int passes = 0;
  int failures = 0;
  int direct_passes = 0;
  int nested_passes = 0;

  initial forever #1 clk = ~clk;

  function automatic int capture_initializer(input int value);
    initializer_calls++;
    return value;
  endfunction

  property p_unbounded_antecedent(local input int expected);
    int saved = capture_initializer(expected);
    int endpoint_value;
    disable iff (cancel)
        1'b1 ##[1:$] (endpoint, endpoint_value = current) |->
            ##1 current == endpoint_value + 1 && saved == expected;
  endproperty

  property p_nested_unbounded_antecedent;
    disable iff (cancel)
        (1'b1 ##[1:2] outer_endpoint) |->
            ((1'b1 ##[1:$] endpoint) |-> ##1 1'b1);
  endproperty

  task automatic arm(input int expected);
    assert property (@(posedge clk) 1'b1 |-> p_unbounded_antecedent(expected)) begin
      passes++;
      $display("UNBOUNDED_PASS current=%0d", current);
    end else begin
      failures++;
      $display("UNBOUNDED_FAIL current=%0d", current);
    end
  endtask

  task automatic arm_direct(input int expected);
    assert property (@(posedge clk) p_unbounded_antecedent(expected)) begin
      direct_passes++;
      $display("DIRECT_UNBOUNDED_PASS");
    end
  endtask

  task automatic arm_nested;
    assert property (@(posedge clk) p_nested_unbounded_antecedent) begin
      nested_passes++;
      $display("NESTED_UNBOUNDED_PASS");
    end
  endtask

  task automatic wait_ticks(input int count);
    repeat (count) @(negedge clk);
  endtask

  initial begin
    $assertvacuousoff;

    // Two endpoints from one property activation must retain independent payload and both
    // publish their consequences before the producer is canceled.
    current = 100;
    arm(100);
    @(negedge clk);
    endpoint = 1;
    current = 11;
    @(negedge clk);
    current = 12;
    @(negedge clk);
    endpoint = 0;
    current = 13;
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;

    // One endpoint passes and the next fails. A shared endpoint_value would corrupt the first
    // consequence, while collapsing multiplicity would lose one action.
    current = 200;
    arm(200);
    @(negedge clk);
    endpoint = 1;
    current = 21;
    @(negedge clk);
    current = 22;
    @(negedge clk);
    endpoint = 0;
    current = 99;
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;

    // Cancellation after an endpoint has spawned its delayed consequence must kill both the
    // open-ended producer and the child without publishing an outcome.
    current = 300;
    arm(300);
    @(negedge clk);
    endpoint = 1;
    current = 31;
    @(negedge clk);
    cancel = 1;
    current = 32;
    #0.2;
    cancel = 0;
    endpoint = 0;
    wait_ticks(2);

    // A producer with no endpoint is cancellable, and an initially-disabled activation must
    // not execute its property-local initializer.
    current = 400;
    arm(400);
    wait_ticks(2);
    cancel = 1;
    #0.2;
    cancel = 0;
    cancel = 1;
    arm(500);
    @(negedge clk);
    cancel = 0;
    wait_ticks(2);

    // Direct property-instance use shares the same producer but has no outer implication
    // wrapper. Its local formal and declaration initializer still belong to one activation.
    current = 700;
    arm_direct(700);
    @(negedge clk);
    endpoint = 1;
    current = 71;
    @(negedge clk);
    endpoint = 0;
    current = 72;
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;

    // A finite outer producer may finish its search while the consequence it spawned remains
    // an unbounded inner producer. The root outstanding barrier must retain that descendant,
    // without requiring the inner producer itself to terminate normally.
    current = 800;
    arm_nested();
    @(negedge clk);
    outer_endpoint = 1;
    @(negedge clk);
    outer_endpoint = 0;
    endpoint = 1;
    current = 81;
    @(negedge clk);
    current = 82;
    @(negedge clk);
    endpoint = 0;
    current = 83;
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;
    wait_ticks(2);

    // Assertion control must kill both the open producer and a detached child consequence.
    current = 900;
    arm(900);
    wait_ticks(2);
    `checkd(initializer_calls, 6);
    endpoint = 1;
    current = 91;
    @(negedge clk);
    $assertkill;
    endpoint = 0;
    current = 92;
    wait_ticks(2);
    $asserton;
    endpoint = 1;
    current = 93;
    wait_ticks(2);
    endpoint = 0;
    current = 94;
    wait_ticks(1);

    // Leave one unmatched unbounded producer alive at EOS. It must not create an ordinary
    // pass/fail action; $assertvacuousoff also protects the vacuous implication boundary.
    current = 600;
    arm(600);
    wait_ticks(2);

    `checkd(initializer_calls, 7);
    `checkd(passes, 3);
    `checkd(failures, 1);
    `checkd(direct_passes, 1);
    `checkd(nested_passes, 2);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
