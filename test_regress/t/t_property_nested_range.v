// DESCRIPTION: Verilator: ranged named property with attempt-local state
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
  int current = 0;
  int initializer_calls = 0;
  int direct_passes = 0;
  int direct_fails = 0;
  int implied_passes = 0;
  int implied_fails = 0;
  int or_passes = 0;
  int or_fails = 0;
  int not_passes = 0;
  int not_fails = 0;
  int named_passes = 0;
  int named_fails = 0;
  int cover_hits = 0;
  int antecedent_initializer_calls = 0;
  int multi_passes = 0;
  int multi_fails = 0;
  int nested_multi_passes = 0;

  initial forever #1 clk = ~clk;

  function automatic int capture_initializer(input int value);
    initializer_calls++;
    return value;
  endfunction

  property p_ranged(local input int expected);
    int saved = capture_initializer(expected);
    int matched;
    disable iff (cancel)
        (1'b1, matched = expected) ##[1:3]
            endpoint && current == saved + 2 && matched == saved;
  endproperty

  sequence s_named_range;
    1'b1 ##[1:2] endpoint && current == 202;
  endsequence

  property p_named_range;
    disable iff (cancel) s_named_range;
  endproperty

  function automatic int capture_antecedent_initializer(input int value);
    antecedent_initializer_calls++;
    return value;
  endfunction

  property p_ranged_antecedent(local input int expected);
    int saved = capture_antecedent_initializer(expected);
    int endpoint_value;
    disable iff (cancel)
        1'b1 ##[1:2] (endpoint, endpoint_value = current) |->
            ##1 current == endpoint_value + 1 && saved == expected;
  endproperty

  property p_nested_ranged_antecedent;
    disable iff (cancel)
        (1'b1 ##[1:2] endpoint) |->
            ((1'b1 ##[1:2] endpoint) |-> ##1 1'b1);
  endproperty

  // IEEE 1800-2023 16.8, 16.9, and 16.12: the nested property remains one
  // property outcome even though its sequence body has several candidate
  // endpoints. Each invocation owns its formal, initializer, match item, and
  // asynchronous disable state.
  task automatic arm_direct(input int expected);
    assert property (@(posedge clk) p_ranged(expected)) begin
      direct_passes++;
      $display("DIRECT_PASS");
    end else begin
      direct_fails++;
      $display("DIRECT_FAIL");
    end
  endtask

  task automatic arm_implied(input int expected);
    assert property (@(posedge clk) 1'b1 |-> p_ranged(expected)) begin
      implied_passes++;
      $display("IMPLIED_PASS");
    end else begin
      implied_fails++;
      $display("IMPLIED_FAIL");
    end
  endtask

  task automatic arm_or(input int expected, input bit rhs);
    assert property (@(posedge clk) p_ranged(expected) or (1'b1 ##2 rhs)) begin
      or_passes++;
      $display("OR_PASS");
    end else begin
      or_fails++;
      $display("OR_FAIL");
    end
  endtask

  task automatic arm_not(input int expected);
    assert property (@(posedge clk) not p_ranged(expected)) begin
      not_passes++;
      $display("NOT_PASS");
    end else begin
      not_fails++;
      $display("NOT_FAIL");
    end
  endtask

  task automatic arm_named;
    assert property (@(posedge clk) 1'b1 |-> p_named_range) begin
      named_passes++;
      $display("NAMED_PASS");
    end else begin
      named_fails++;
      $display("NAMED_FAIL");
    end
  endtask

  task automatic arm_cover(input int expected);
    cover property (@(posedge clk) 1'b1 |-> p_ranged(expected)) begin
      cover_hits++;
      $display("RANGE_COVER");
    end
  endtask

  task automatic arm_multi(input int expected);
    assert property (@(posedge clk) 1'b1 |-> p_ranged_antecedent(expected)) begin
      multi_passes++;
      $display("MULTI_PASS current=%0d", current);
    end else begin
      multi_fails++;
      $display("MULTI_FAIL current=%0d", current);
    end
  endtask

  task automatic arm_nested_multi;
    assert property (@(posedge clk) 1'b1 |-> p_nested_ranged_antecedent) begin
      nested_multi_passes++;
      $display("NESTED_MULTI_PASS");
    end
  endtask

  task automatic wait_ticks(input int count);
    repeat (count) @(negedge clk);
  endtask

  initial begin
    $assertvacuousoff;

    // Adjacent activations retain distinct payloads. The older attempt uses
    // its second endpoint on the same tick that the newer attempt rejects its
    // first endpoint; the newer attempt then matches its second endpoint.
    @(negedge clk);
    current = 10;
    arm_direct(10);
    @(negedge clk);
    current = 20;
    arm_direct(20);
    @(negedge clk);
    endpoint = 1;
    current = 12;
    @(negedge clk);
    current = 22;
    @(negedge clk);
    endpoint = 0;

    // Exhaust all three candidate endpoints exactly once.
    current = 30;
    arm_direct(30);
    wait_ticks(4);

    // An asynchronous pulse cancels an active range search. An assertion
    // activated while disable is already true runs neither its initializer nor
    // an action block.
    current = 40;
    arm_direct(40);
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;
    endpoint = 1;
    current = 42;
    wait_ticks(4);
    endpoint = 0;
    cancel = 1;
    arm_direct(50);
    @(negedge clk);
    cancel = 0;
    wait_ticks(4);

    // The implication consequence preserves both the lower and upper range
    // endpoint, then reports one failure only after complete exhaustion.
    current = 60;
    arm_implied(60);
    @(negedge clk);
    endpoint = 1;
    current = 62;
    @(negedge clk);
    endpoint = 0;
    current = 70;
    arm_implied(70);
    wait_ticks(3);
    endpoint = 1;
    current = 72;
    @(negedge clk);
    endpoint = 0;
    current = 80;
    arm_implied(80);
    wait_ticks(4);

    // Property or observes one Boolean result from the range. It may resolve
    // through either side, but reports only once per activation.
    current = 90;
    arm_or(90, 0);
    @(negedge clk);
    endpoint = 1;
    current = 92;
    @(negedge clk);
    endpoint = 0;
    current = 100;
    arm_or(100, 1);
    wait_ticks(4);
    current = 110;
    arm_or(110, 0);
    wait_ticks(4);

    // Property not complements the completed range truth but does not turn a
    // disabled evaluation into an outcome.
    current = 120;
    arm_not(120);
    wait_ticks(4);
    current = 130;
    arm_not(130);
    @(negedge clk);
    endpoint = 1;
    current = 132;
    @(negedge clk);
    endpoint = 0;
    current = 140;
    arm_not(140);
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;
    wait_ticks(4);

    // The same finite-range ownership applies after a named sequence is
    // instantiated inside the independently disabled property.
    current = 200;
    arm_named();
    @(negedge clk);
    current = 202;
    endpoint = 1;
    @(negedge clk);
    endpoint = 0;
    current = 210;
    arm_named();
    wait_ticks(3);

    // Cover observes the same nested endpoint but does not turn complete
    // exhaustion into a hit.
    current = 220;
    arm_cover(220);
    @(negedge clk);
    endpoint = 1;
    current = 222;
    @(negedge clk);
    endpoint = 0;
    current = 230;
    arm_cover(230);
    wait_ticks(4);

    // A ranged antecedent is deliberately not a single outcome. Both matching
    // endpoints start their own consequence and retain the match-item payload.
    current = 300;
    arm_multi(300);
    @(negedge clk);
    endpoint = 1;
    current = 11;
    @(negedge clk);
    current = 12;
    @(negedge clk);
    endpoint = 0;
    current = 13;
    @(negedge clk);

    // The same root activation may publish one pass and one failure without
    // either endpoint overwriting the other's payload.
    current = 400;
    arm_multi(400);
    @(negedge clk);
    endpoint = 1;
    current = 21;
    @(negedge clk);
    current = 22;
    @(negedge clk);
    endpoint = 0;
    current = 99;
    @(negedge clk);

    // Exhaustion is a vacuous implication success and is suppressed by
    // $assertvacuousoff. Cancellation publishes no result, while an initially
    // disabled activation also suppresses its initializer.
    current = 500;
    arm_multi(500);
    wait_ticks(4);
    current = 600;
    arm_multi(600);
    @(negedge clk);
    endpoint = 1;
    current = 31;
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;
    endpoint = 0;
    current = 32;
    wait_ticks(3);
    cancel = 1;
    arm_multi(700);
    @(negedge clk);
    cancel = 0;
    wait_ticks(3);

    // Two nested ranged antecedents produce a Cartesian set of four child
    // consequences. The root activation waits for every descendant without
    // an inner producer waiting on its own parent process.
    endpoint = 0;
    arm_nested_multi();
    @(negedge clk);
    endpoint = 1;
    wait_ticks(4);
    endpoint = 0;
    wait_ticks(2);

    `checkd(initializer_calls, 15);
    `checkd(direct_passes, 2);
    `checkd(direct_fails, 1);
    `checkd(implied_passes, 2);
    `checkd(implied_fails, 1);
    `checkd(or_passes, 2);
    `checkd(or_fails, 1);
    `checkd(not_passes, 1);
    `checkd(not_fails, 1);
    `checkd(named_passes, 1);
    `checkd(named_fails, 1);
    `checkd(cover_hits, 1);
    `checkd(antecedent_initializer_calls, 4);
    `checkd(multi_passes, 3);
    `checkd(multi_fails, 1);
    `checkd(nested_multi_passes, 4);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
