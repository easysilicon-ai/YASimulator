// DESCRIPTION: Verilator: State-selective post-case FSM override arcs
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

module fsm_override_guard (
    input logic clk,
    input logic rst_n,
    input logic start,
    input logic abort_req,
    output logic active
);
  typedef enum logic [1:0] {
    Idle,
    Busy,
    Done,
    Error
  } state_e;

  state_e state_q;
  state_e state_d;

  always_comb begin
    state_d = state_q;
    active = 1'b0;
    case (state_q)
      Idle: if (start) begin
        state_d = Busy;
        active = 1'b1;
      end
      Busy: state_d = Done;
      Done: state_d = Idle;
      Error: state_d = Idle;
      default: state_d = Idle;
    endcase
    if ((state_q == Busy) && abort_req) state_d = Error;
  end

  always_ff @(posedge clk) begin
    if (!rst_n) state_q <= Idle;
    else state_q <= state_d;
  end
endmodule

module t;
  logic clk = 1'b0;
  logic rst_n = 1'b0;
  logic start = 1'b0;
  logic abort_req = 1'b0;
  logic active;

  always #5 clk = ~clk;

  fsm_override_guard u (.*);

  initial begin
    repeat (2) @(negedge clk);
    rst_n = 1'b1;
    start = 1'b1;
    @(negedge clk);
    if (u.state_q != u.Busy) $stop;
    start = 1'b0;
    abort_req = 1'b1;
    @(negedge clk);
    if (u.state_q != u.Error) $stop;
    abort_req = 1'b0;
    @(negedge clk);
    if (u.state_q != u.Idle) $stop;
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
