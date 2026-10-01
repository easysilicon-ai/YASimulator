// DESCRIPTION: Verilator: FSM coverage follows four-state clock edges
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  logic clk = 1'b0;
  bit rst = 1'b1;

  // Keep the state two-state so this test isolates four-state clock sensing.
  typedef enum bit [1:0] {
    IDLE = 2'd0,
    BUSY = 2'd1,
    DONE = 2'd2
  } state_t;
  state_t state /*verilator fsm_reset_arc*/;

  always_ff @(posedge clk) begin
    if (rst) state <= IDLE;
    else begin
      case (state)
        IDLE: state <= BUSY;
        BUSY: state <= DONE;
        DONE: state <= IDLE;
        default: state <= IDLE;
      endcase
    end
  end

  initial begin
    #1 clk = 1'b1;
    #1 clk = 1'b0;
    rst = 1'b0;

    #1 clk = 1'b1;
    #1 clk = 1'b0;
    `checkd(state, BUSY);
    #1 clk = 1'bx;
    #1 clk = 1'b0;
    `checkd(state, DONE);
    #1 clk = 1'bz;
    #1 clk = 1'b0;
    `checkd(state, IDLE);

    #1 clk = 1'b1;
    #1 clk = 1'b0;
    `checkd(state, BUSY);
    #1 clk = 1'bx;
    #1 clk = 1'b0;
    `checkd(state, DONE);
    #1 clk = 1'bz;
    #1 clk = 1'b0;
    `checkd(state, IDLE);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
