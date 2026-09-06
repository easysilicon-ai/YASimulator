// DESCRIPTION: Verilator: nested named property with disable iff
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  timeunit 1ns;
  timeprecision 1ps;

  bit clk = 0;
  bit rst = 1;
  bit req = 0;
  bit ack = 0;
  bit rst_nest = 1;
  bit req_nest = 0;
  bit ack_nest = 0;

  initial forever #1 clk = ~clk;

  property p_ack(bit reset, bit value);
    disable iff (reset) 1'b1 ##1 value;
  endproperty

  // IEEE 1800-2023 16.12: a named property remains a property expression when
  // instantiated as an implication consequent.  Its disable condition cancels
  // the active outer attempt; it is not a Boolean success or failure.
  nested_assert:
  assert property (@(posedge clk) req |-> p_ack(rst, ack))
    $display("NESTED_PASS");
  else $display("NESTED_FAIL");

  nested_cover:
  cover property (@(posedge clk) req |-> p_ack(rst, ack))
    $display("NESTED_COVER");

  nested_nonoverlap_assert:
  assert property (@(posedge clk) req_nest |=> p_ack(rst_nest, ack_nest))
    $display("NESTED_NONOVERLAP_PASS");
  else $display("NESTED_NONOVERLAP_FAIL");

  nested_nonoverlap_cover:
  cover property (@(posedge clk) req_nest |=> p_ack(rst_nest, ack_nest))
    $display("NESTED_NONOVERLAP_COVER");

  initial begin
    $assertvacuousoff;

    // Attempt 1 is canceled between its start and endpoint.
    @(negedge clk);
    rst = 0;
    req = 1;
    @(negedge clk);
    req = 0;
    rst = 1;
    #0.2;
    rst = 0;

    // Attempt 2 completes normally.
    @(negedge clk);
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

    repeat (5) @(negedge clk);
    $display("*-* All Finished *-*");
    $finish;
  end

  initial begin
    // A nonoverlapped consequence activates one assertion clock after req_nest.
    // Pulse reset only after that activation, then prove normal pass and fail paths.
    @(negedge clk);
    rst_nest = 0;
    req_nest = 1;
    @(negedge clk);
    req_nest = 0;
    @(negedge clk);
    rst_nest = 1;
    #0.2;
    rst_nest = 0;

    @(negedge clk);
    req_nest = 1;
    @(negedge clk);
    req_nest = 0;
    @(negedge clk);
    ack_nest = 1;

    @(negedge clk);
    req_nest = 1;
    ack_nest = 0;
    @(negedge clk);
    req_nest = 0;
  end
endmodule
