// DESCRIPTION: Verilator: Four-state strength resolution and pull devices
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0x exp=%0x (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module StrengthChild(output wire logic value);
  assign (strong0, weak1) value = 1'bx;
endmodule

module t;
  bit [1:0] select0;
  bit [1:0] select1;
  wire logic value;
  wire logic strong_known0;
  wire logic strong_known1;
  wire logic asymmetric_x_pull0;
  wire logic asymmetric_x_pull1;
  wire logic asymmetric_x_strong0;
  wire logic asymmetric_x_strong1;
  wire logic hierarchical_strength;
  wire logic pulled_up;
  wire logic pulled_down;
  tri0 logic default_down;
  tri1 logic default_up;
  supply0 supply_down;
  supply1 supply_up;
  supply0 supply_down_driven;
  supply1 supply_up_driven;
  logic pull_driver;
  logic pull_enable;

  StrengthChild strength_child(.value(hierarchical_strength));

  function automatic logic decode(input bit [1:0] select);
    case (select)
      0: decode = 1'b0;
      1: decode = 1'b1;
      2: decode = 1'bx;
      3: decode = 1'bz;
    endcase
  endfunction

  function automatic logic expected(input bit [1:0] lhs, input bit [1:0] rhs);
    case ({lhs, rhs})
      4'h0: expected = 1'b0;
      4'h1: expected = 1'bx;
      4'h2: expected = 1'bx;
      4'h3: expected = 1'b0;
      4'h4: expected = 1'bx;
      4'h5: expected = 1'b1;
      4'h6: expected = 1'bx;
      4'h7: expected = 1'b1;
      4'h8: expected = 1'bx;
      4'h9: expected = 1'bx;
      4'ha: expected = 1'bx;
      4'hb: expected = 1'bx;
      4'hc: expected = 1'b0;
      4'hd: expected = 1'b1;
      4'he: expected = 1'bx;
      4'hf: expected = 1'bz;
    endcase
  endfunction

  assign (strong0, weak1) value = decode(select0);
  assign (weak0, strong1) value = decode(select1);

  assign (weak0, weak1) strong_known0 = 1'bx;
  assign (strong0, strong1) strong_known0 = 1'b0;

  assign (weak0, weak1) strong_known1 = 1'bx;
  assign (strong0, strong1) strong_known1 = 1'b1;

  assign (strong0, weak1) asymmetric_x_pull0 = 1'bx;
  assign (pull0, pull1) asymmetric_x_pull0 = 1'b0;
  assign (strong0, weak1) asymmetric_x_pull1 = 1'bx;
  assign (pull0, pull1) asymmetric_x_pull1 = 1'b1;
  assign (weak0, strong1) asymmetric_x_strong0 = 1'bx;
  assign (pull0, pull1) asymmetric_x_strong0 = 1'b0;
  assign (weak0, strong1) asymmetric_x_strong1 = 1'bx;
  assign (pull0, pull1) asymmetric_x_strong1 = 1'b1;
  assign (pull0, pull1) hierarchical_strength = 1'b0;

  pullup (pulled_up);
  pulldown (pulled_down);
  assign pulled_up = pull_enable ? pull_driver : 1'bz;
  assign pulled_down = pull_enable ? pull_driver : 1'bz;
  assign default_up = pull_enable ? pull_driver : 1'bz;
  assign default_down = pull_enable ? pull_driver : 1'bz;
  assign (strong0, strong1) supply_down_driven = 1'b1;
  assign (strong0, strong1) supply_up_driven = 1'b0;

  initial begin
    for (int lhs = 0; lhs < 4; ++lhs) begin
      for (int rhs = 0; rhs < 4; ++rhs) begin
        select0 = lhs[1:0];
        select1 = rhs[1:0];
        #1;
        `checkh(value, expected(lhs[1:0], rhs[1:0]));
      end
    end
    `checkh(strong_known0, 1'b0);
    `checkh(strong_known1, 1'b1);
    `checkh(asymmetric_x_pull0, 1'b0);
    `checkh(asymmetric_x_pull1, 1'bx);
    `checkh(asymmetric_x_strong0, 1'bx);
    `checkh(asymmetric_x_strong1, 1'b1);
    `checkh(hierarchical_strength, 1'b0);
    pull_enable = 1'b0;
    #1;
    `checkh(pulled_up, 1'b1);
    `checkh(pulled_down, 1'b0);
    `checkh(default_up, 1'b1);
    `checkh(default_down, 1'b0);
    `checkh(supply_up, 1'b1);
    `checkh(supply_down, 1'b0);
    `checkh(supply_up_driven, 1'b1);
    `checkh(supply_down_driven, 1'b0);
    pull_enable = 1'b1;
    for (int data = 0; data < 4; ++data) begin
      pull_driver = decode(data[1:0]);
      #1;
      `checkh(pulled_up, data == 3 ? 1'b1 : decode(data[1:0]));
      `checkh(pulled_down, data == 3 ? 1'b0 : decode(data[1:0]));
      `checkh(default_up, data == 3 ? 1'b1 : decode(data[1:0]));
      `checkh(default_down, data == 3 ? 1'b0 : decode(data[1:0]));
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
