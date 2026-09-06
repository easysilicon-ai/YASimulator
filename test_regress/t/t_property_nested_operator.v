// DESCRIPTION: Verilator: stateful named property operands of property operators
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
  int current = 0;
  int initializer_calls = 0;
  int and_passes = 0;
  int and_fails = 0;
  int or_passes = 0;
  int or_fails = 0;
  int implies_passes = 0;
  int implies_fails = 0;
  int iff_passes = 0;
  int iff_fails = 0;
  int not_passes = 0;
  int not_fails = 0;

  initial forever #1 clk = ~clk;

  function automatic int capture_initializer(input int value);
    initializer_calls++;
    return value;
  endfunction

  property p_stateful(local input int expected);
    int saved = capture_initializer(expected);
    int matched;
    disable iff (cancel)
        (1'b1, matched = expected) ##2 current == saved + 2 && matched == saved;
  endproperty

  // IEEE 1800-2023 16.12.3 through 16.12.6: a named property remains a property
  // operand under not, and, or, implies, and iff. Every invocation below must
  // retain its own local-input, declaration initializer, and match-item state.
  task automatic arm_and(input int expected, input bit rhs);
    assert property (@(posedge clk) p_stateful(expected) and (1'b1 ##1 rhs)) begin
      and_passes++;
      $display("AND_PASS");
    end else begin
      and_fails++;
      $display("AND_FAIL");
    end
  endtask

  task automatic arm_or(input int expected, input bit rhs);
    assert property (@(posedge clk) p_stateful(expected) or (1'b1 ##1 rhs)) begin
      or_passes++;
      $display("OR_PASS");
    end else begin
      or_fails++;
      $display("OR_FAIL");
    end
  endtask

  task automatic arm_implies(input int expected, input bit rhs);
    assert property (@(posedge clk) p_stateful(expected) implies (1'b1 ##1 rhs)) begin
      implies_passes++;
      $display("IMPLIES_PASS");
    end else begin
      implies_fails++;
      $display("IMPLIES_FAIL");
    end
  endtask

  task automatic arm_iff(input int expected, input bit rhs);
    assert property (@(posedge clk) p_stateful(expected) iff (1'b1 ##1 rhs)) begin
      iff_passes++;
      $display("IFF_PASS");
    end else begin
      iff_fails++;
      $display("IFF_FAIL");
    end
  endtask

  task automatic arm_not(input int expected);
    assert property (@(posedge clk) not p_stateful(expected)) begin
      not_passes++;
      $display("NOT_PASS");
    end else begin
      not_fails++;
      $display("NOT_FAIL");
    end
  endtask

  task automatic settle(input int final_value);
    @(negedge clk);
    @(negedge clk);
    current = final_value;
    @(negedge clk);
  endtask

  initial begin
    $assertvacuousoff;

    // Two adjacent starts prove that both the property operator and nested
    // property state belong to the individual procedural assertion activation.
    @(negedge clk);
    current = 10;
    arm_and(10, 1);
    @(negedge clk);
    current = 20;
    arm_and(20, 1);
    @(negedge clk);
    current = 12;
    @(negedge clk);
    current = 22;
    @(negedge clk);

    // A nested-property failure decides and. An active cancellation and an
    // initially disabled activation must publish no enclosing outcome; the
    // initially disabled activation must also suppress its initializer.
    current = 30;
    arm_and(30, 1);
    settle(31);
    current = 40;
    arm_and(40, 1);
    @(negedge clk);
    cancel = 1;
    #0.2;
    cancel = 0;
    repeat (3) @(negedge clk);
    cancel = 1;
    arm_and(50, 1);
    @(negedge clk);
    cancel = 0;
    repeat (3) @(negedge clk);

    // or short-circuits on either successful operand and rejects only after
    // both operands reject.
    current = 60;
    arm_or(60, 0);
    settle(62);
    current = 70;
    arm_or(70, 1);
    settle(71);
    current = 80;
    arm_or(80, 0);
    settle(81);

    // Property implies is true for a rejecting left operand and false when a
    // successful left operand is paired with a rejecting right operand.
    current = 90;
    arm_implies(90, 0);
    settle(91);
    current = 100;
    arm_implies(100, 0);
    settle(102);

    // iff succeeds when both operands have the same outcome and fails when
    // their outcomes differ.
    current = 110;
    arm_iff(110, 1);
    settle(112);
    current = 120;
    arm_iff(120, 0);
    settle(121);
    current = 130;
    arm_iff(130, 0);
    settle(132);

    // Property not complements pass/fail without converting disable into an
    // outcome.
    current = 140;
    arm_not(140);
    settle(142);
    current = 150;
    arm_not(150);
    settle(151);

    `checkd(initializer_calls, 14);
    `checkd(and_passes, 2);
    `checkd(and_fails, 1);
    `checkd(or_passes, 2);
    `checkd(or_fails, 1);
    `checkd(implies_passes, 1);
    `checkd(implies_fails, 1);
    `checkd(iff_passes, 2);
    `checkd(iff_fails, 1);
    `checkd(not_passes, 1);
    `checkd(not_fails, 1);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
