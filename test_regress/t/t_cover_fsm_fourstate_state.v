// DESCRIPTION: Verilator: Four-state FSM state and arc coverage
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
  bit clk = 1'b0;
  bit rst = 1'b1;
  bit rst_n = 1'b0;
  logic [1:0] state /* verilator fsm_reset_arc */;
  logic [1:0] mixed_state;
  logic [1:0] mixed_default_state;
  bit side_flag;
  bit default_side_flag;
  logic [64:0] wide_state /* verilator fsm_reset_arc */;

  always_ff @(posedge clk) begin
    if (rst) state <= 2'b00;
    else begin
      case (state)
        2'b00: state <= 2'b0x;
        2'b0x: state <= 2'b0z;
        2'b0z: state <= 2'b00;
        2'b11: state <= 2'b00;
        default: state <= 2'b00;
      endcase
    end
  end

  // An extra side effect in one arm is outside the direct-transition subset.
  // The detector must not infer a partial graph for this state variable.
  always_ff @(posedge clk) begin
    if (rst) mixed_state <= 2'b00;
    else begin
      case (mixed_state)
        2'b00: mixed_state <= 2'b0x;
        2'b0x: begin
          mixed_state <= 2'b0z;
          side_flag <= 1'b1;
        end
        2'b0z: mixed_state <= 2'b00;
        default: mixed_state <= 2'b00;
      endcase
    end
  end

  // A non-direct default arm must not leave a partially inferred graph.
  always_ff @(posedge clk) begin
    if (rst) mixed_default_state <= 2'b00;
    else begin
      case (mixed_default_state)
        2'b00: mixed_default_state <= 2'b0x;
        2'b0x: mixed_default_state <= 2'b00;
        default: begin
          mixed_default_state <= 2'b00;
          default_side_flag <= 1'b1;
        end
      endcase
    end
  end

  always_ff @(posedge clk) begin
    if (!rst_n) wide_state <= 65'h1_0000_0000_0000_0000;
    else begin
      case (wide_state)
        65'h1_0000_0000_0000_0000: wide_state <= 65'h1_0000_0000_0000_000x;
        65'h1_0000_0000_0000_000x: wide_state <= 65'h1_0000_0000_0000_000z;
        65'h1_0000_0000_0000_000z: wide_state <= 65'h1_0000_0000_0000_0000;
        default: wide_state <= 65'h1_0000_0000_0000_0000;
      endcase
    end
  end

  initial begin
    #1 clk = 1'b1;
    #1 clk = 1'b0;
    `checkd(state, 2'b00);
    `checkd(wide_state, 65'h1_0000_0000_0000_0000);
    rst = 1'b0;
    rst_n = 1'b1;

    #1 clk = 1'b1;
    #1 clk = 1'b0;
    `checkd(state, 2'b0x);
    `checkd(wide_state, 65'h1_0000_0000_0000_000x);
    #1 clk = 1'b1;
    #1 clk = 1'b0;
    `checkd(state, 2'b0z);
    `checkd(wide_state, 65'h1_0000_0000_0000_000z);
    `checkd(side_flag, 1'b1);
    #1 clk = 1'b1;
    #1 clk = 1'b0;
    `checkd(state, 2'b00);
    `checkd(wide_state, 65'h1_0000_0000_0000_0000);
    #1 clk = 1'b1;
    #1 clk = 1'b0;
    `checkd(state, 2'b0x);
    `checkd(wide_state, 65'h1_0000_0000_0000_000x);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
