// DESCRIPTION: Verilator: Four-state toggle, expression, FSM, user, SVA and covergroup coverage
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic clk = 0;
  bit rst = 1;
  logic a = 0;
  logic b = 0;
  logic [1:0] observed = 0;
  typedef enum bit [1:0] {IDLE, BUSY, DONE} state_t;
  state_t state /*verilator fsm_reset_arc*/;

  always #5 clk = ~clk;

  always_ff @(posedge clk) begin
    if (rst) state <= IDLE;
    else case (state)
      IDLE: state <= a ? BUSY : IDLE;
      BUSY: state <= DONE;
      default: state <= IDLE;
    endcase
  end

  cover property (@(posedge clk) !rst && a);
  cover property (@(posedge clk) !rst && a && b);
  cover property (@(posedge clk) observed === 2'b0x);
  cover property (@(posedge clk) observed === 2'b0z);

  covergroup cg @(posedge clk);
    cp: coverpoint observed {
      bins zero = {2'b00};
      bins unknown = {2'b0x};
      bins highz = {2'b0z};
    }
  endgroup
  cg coverage = new;

  initial begin
    #11 rst = 0;
    a = 1;
    observed = 2'b0x;
    if (a && !b) cover (1);
    #10 observed = 2'b0z;
    a = 0;
    #10 observed = 2'b00;
    a = 1;
    #20;
    $write("*-* All Finished *-*\n");
    $finish;
  end

  logic [64:0] wide = '0;
  initial begin
    #12 wide[64] = 1'b1;
    wide[32] = 1'bx;
    #10 wide[32] = 1'bz;
    #10 wide[32] = 1'b0;
  end
endmodule
