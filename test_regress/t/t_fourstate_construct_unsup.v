// DESCRIPTION: Verilator: Unsupported four-state language constructs
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module FourOutput(output logic [1:0] value);
  assign value = 2'bxz;
endmodule

module BitOutput(output var bit [1:0] value);
  assign value = 2'b01;
endmodule

module HierDrivers(output tri logic value);
  assign value = t.hier_a;
  assign value = t.hier_b;
endmodule

module t;
  logic condition = 1'bx;
  logic pin_a;
  logic pin_b;
  logic [3:0] pin_bus;
  logic [1:0] pin_index;
  logic hier_a;
  logic hier_b;
  wire hier_value;
  logic [31:0] fourstate_fd;
  string selected;
  wire logic delayed;
  wire logic delayed_multi;
  triand logic strength_net;

  FourOutput four_output(.value({pin_a, pin_b}));
  FourOutput four_output_dynamic(.value(pin_bus[pin_index+:2]));
  BitOutput bit_output(.value({pin_a, pin_b}));
  BitOutput bit_output_const(.value(2'bxz));
  HierDrivers hier_drivers(.value(hier_value));

  assign selected = condition ? "yes" : "no";
  assign #1 delayed = condition;
  assign #(1, 2) delayed_multi = condition;
  assign (strong1, strong0) strength_net = condition ? 1'b1 : 1'bz;
  assign (weak1, weak0) strength_net = condition ? 1'b0 : 1'bz;
  initial $fflush(fourstate_fd);
  string yes_value = "yes";
  string no_value = "no";
  string selected_string;
  assign selected_string = condition ? yes_value : no_value;
endmodule
