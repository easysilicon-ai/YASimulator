// DESCRIPTION: Verilator: Sized implicit net drivers and pull primitive arrays
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do begin \
  automatic int check_got = int'(gotv); \
  if (check_got !== (expv)) begin \
    $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, check_got, (expv)); \
    `stop; \
  end \
end while (0);
// verilog_format: on

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0x exp=%0x\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0);
// verilog_format: on

module PullWidth #(parameter W = 4) (output bit done);
  tri0 [W+2:3] down;
  tri1 [W+2:3] up;
  supply0 [W+2:3] supply_down;
  supply1 [W+2:3] supply_up;
  wire [3:W+2] pulled_down;
  wire [3:W+2] pulled_up;
  logic [W-1:0] driver;
  bit enable;
  pullup pu[W-1:0](pulled_up);
  pulldown pd[W-1:0](pulled_down);
  assign up = enable ? driver : 'z;
  assign down = enable ? driver : 'z;
  assign pulled_up = enable ? driver : 'z;
  assign pulled_down = enable ? driver : 'z;
  assign supply_up = driver;
  assign supply_down = driver;
  initial begin
    enable = 0;
    driver = '0;
    #1;
    `checkh(up, {W{1'b1}});
    `checkh(down, {W{1'b0}});
    `checkh(pulled_up, {W{1'b1}});
    `checkh(pulled_down, {W{1'b0}});
    for (int i = 0; i < 4; ++i) begin
      case (i)
        0: driver = '0;
        1: driver = '1;
        2: driver = 'x;
        3: driver = 'z;
      endcase
      enable = 1;
      #1;
      `checkh(up, i == 3 ? {W{1'b1}} : driver);
      `checkh(down, i == 3 ? {W{1'b0}} : driver);
      `checkh(pulled_up, i == 3 ? {W{1'b1}} : driver);
      `checkh(pulled_down, i == 3 ? {W{1'b0}} : driver);
      `checkh(supply_up, {W{1'b1}});
      `checkh(supply_down, {W{1'b0}});
    end
    done = 1;
  end
endmodule

module t;
  bit done1, done4, done33, done65, done257;
  PullWidth #(1) w1(done1);
  PullWidth #(4) w4(done4);
  PullWidth #(33) w33(done33);
  PullWidth #(65) w65(done65);
  PullWidth #(257) w257(done257);
  initial begin
    wait (done1 && done4 && done33 && done65 && done257);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
