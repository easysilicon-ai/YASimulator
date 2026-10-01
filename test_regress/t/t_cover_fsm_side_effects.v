// DESCRIPTION: Verilator: Two-process FSM arcs with output side effects and a later override
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module fsm_side_effects (
    input logic clk,
    input logic rst_n,
    input logic trigger,
    input logic ack,
    input logic ping,
    input logic sigint,
    output logic out
);
  typedef enum logic [2:0] {
    Idle,
    AlertHsPhase1,
    AlertHsPhase2,
    PingHsPhase1,
    Pause0,
    Pause1
  } state_e;

  state_e state_q;
  state_e state_d;

  always_comb begin
    state_d = state_q;
    out = 1'b0;
    case (state_q)
      Idle: if (trigger) begin
        state_d = ping ? PingHsPhase1 : AlertHsPhase1;
        out = 1'b1;
      end
      AlertHsPhase1: if (ack) begin
        state_d = AlertHsPhase2;
      end else begin
        out = 1'b1;
      end
      AlertHsPhase2: if (!ack) begin
        state_d = Pause0;
        out = 1'b1;
      end
      PingHsPhase1: begin
        state_d = Pause0;
        out = 1'b1;
      end
      Pause0: state_d = Pause1;
      Pause1: state_d = Idle;
      default: state_d = Idle;
    endcase
    if (sigint) begin
      state_d = Idle;
      out = 1'b0;
    end
  end

  always_ff @(posedge clk) begin
    if (!rst_n) state_q <= Idle;
    else state_q <= state_d;
  end
endmodule

module t;
  logic clk = 1'b0;
  logic rst_n = 1'b0;
  logic trigger = 1'b0;
  logic ack = 1'b0;
  logic sigint = 1'b0;
  logic out;

  always #5 clk = ~clk;

  fsm_side_effects u (
      .clk(clk),
      .rst_n(rst_n),
      .trigger(trigger),
      .ack(ack),
      .ping(ack),
      .sigint(sigint),
      .out(out)
  );

  initial begin
    repeat (2) @(negedge clk);
    rst_n = 1'b1;
    trigger = 1'b1;

    @(negedge clk);
    `checkd(out, 1'b1);
    trigger = 1'b0;
    ack = 1'b1;

    @(negedge clk);
    `checkd(out, 1'b0);
    ack = 1'b0;

    repeat (3) @(negedge clk);
    trigger = 1'b1;

    @(negedge clk);
    `checkd(out, 1'b1);
    trigger = 1'b0;
    ack = 1'b1;
    sigint = 1'b1;

    @(negedge clk);
    `checkd(out, 1'b0);
    sigint = 1'b0;
    ack = 1'b0;

    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
