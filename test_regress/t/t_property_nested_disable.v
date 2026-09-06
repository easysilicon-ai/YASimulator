// DESCRIPTION: Verilator: nested named property with disable iff
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  bit rst = 1;
  bit req = 0;
  bit ack = 0;

  initial forever #1 clk = ~clk;

  property p_ack;
    disable iff (rst) 1'b1 ##1 ack;
  endproperty

  // IEEE 1800-2023 16.12: a named property remains a property expression when
  // instantiated as an implication consequent.  Its disable condition cancels
  // the active outer attempt; it is not a Boolean success or failure.
  nested_assert:
  assert property (@(posedge clk) req |-> p_ack)
    $display("NESTED_PASS");
  else $display("NESTED_FAIL");

  nested_cover:
  cover property (@(posedge clk) req |-> p_ack)
    $display("NESTED_COVER");

  initial begin
    $assertvacuousoff;

    // Attempt 1 is canceled between its start and endpoint.
    @(negedge clk);
    rst = 0;
    req = 1;
    @(negedge clk);
    req = 0;
    rst = 1;

    // Attempt 2 completes normally.
    @(negedge clk);
    rst = 0;
    req = 1;
    @(negedge clk);
    req = 0;
    ack = 1;

    // Attempt 3 rejects normally.
    @(negedge clk);
    req = 1;
    ack = 0;
    @(negedge clk);
    req = 0;

    @(negedge clk);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
