// DESCRIPTION: Verilator: FSM coverage for an asynchronous-reset UART-style state machine
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
    input clk
);
  typedef enum logic {
    BRK_CHK,
    BRK_WAIT
  } break_st_e;
  typedef enum logic {
    TWO_IDLE,
    TWO_BUSY
  } two_st_e;
  typedef enum logic [1:0] {
    IF_IDLE = 2'd0,
    IF_BUSY = 2'd1,
    IF_ERR = 2'd2
  } if_st_e;

  int cyc;
  logic rst_n;
  logic rx_in;
  logic event_rx_break_err;
  break_st_e break_st_q;
  two_st_e two_st_q;
  two_st_e two_st_d;
  if_st_e if_st_q;

  initial begin
    cyc = 0;
    rst_n = 0;
    rx_in = 0;
    event_rx_break_err = 0;
  end

  always @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 1) rst_n <= 1;
    if (cyc == 2) event_rx_break_err <= 1;
    if (cyc == 3) event_rx_break_err <= 0;
    if (cyc == 4) rx_in <= 1;
    if (cyc == 5) rx_in <= 0;
  end

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) break_st_q <= BRK_CHK;
    else begin
      unique case (break_st_q)
        BRK_CHK: begin
          if (event_rx_break_err) break_st_q <= BRK_WAIT;
        end
        BRK_WAIT: begin
          if (rx_in) break_st_q <= BRK_CHK;
        end
        default: break_st_q <= BRK_CHK;
      endcase
    end
  end

  always_comb begin
    two_st_d = two_st_q;
    case (two_st_q)
      TWO_IDLE: if (event_rx_break_err) two_st_d = TWO_BUSY;
      TWO_BUSY: two_st_d = TWO_IDLE;
      default: two_st_d = TWO_IDLE;
    endcase
  end

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) two_st_q <= TWO_IDLE;
    else two_st_q <= two_st_d;
  end

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) if_st_q <= IF_IDLE;
    else if (if_st_q == IF_IDLE) begin
      if_st_q <= IF_BUSY;
    end else if (if_st_q == IF_BUSY) begin
      if_st_q <= IF_IDLE;
    end
  end

  always @(negedge clk) begin
    if (cyc == 3) `checkh(if_st_q, IF_BUSY);
    if (cyc == 4) begin
      `checkh(break_st_q, BRK_WAIT);
      `checkh(two_st_q, TWO_BUSY);
    end
    if (cyc == 6) begin
      `checkh(break_st_q, BRK_CHK);
      `checkh(two_st_q, TWO_IDLE);
      `checkh(if_st_q, IF_IDLE);
    end
    if (cyc == 8) $finish;
  end
endmodule
