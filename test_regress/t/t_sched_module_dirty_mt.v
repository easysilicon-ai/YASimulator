// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  timeunit 1ns;
  timeprecision 1ps;
  bit clock = 0;
  int ticks = 0;
  logic [31:0] checksum;
  int expected;
  logic [31:0] value0;
  logic [31:0] value1;
  logic [31:0] value2;
  logic [31:0] value3;
  logic [31:0] value4;
  logic [31:0] value5;
  logic [31:0] value6;
  logic [31:0] value7;
  logic [31:0] value8;
  logic [31:0] value9;
  logic [31:0] value10;
  logic [31:0] value11;
  logic [31:0] value12;
  logic [31:0] value13;
  logic [31:0] value14;
  logic [31:0] value15;
  always #0.5 clock = ~clock;
  always @(posedge clock) ++ticks;
  always_comb checksum = value0 * 32'd1 + value1 * 32'd2 + value2 * 32'd3 + value3 * 32'd4 + value4 * 32'd5 + value5 * 32'd6 + value6 * 32'd7 + value7 * 32'd8 + value8 * 32'd9 + value9 * 32'd10 + value10 * 32'd11 + value11 * 32'd12 + value12 * 32'd13 + value13 * 32'd14 + value14 * 32'd15 + value15 * 32'd16;
  initial begin
    value0 = 32'd0;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value0 <= 32'd0 + 32'(step);
    end
  end
  initial begin
    value1 = 32'd1;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value1 <= 32'd1 + 32'(step);
    end
  end
  initial begin
    value2 = 32'd2;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value2 <= 32'd2 + 32'(step);
    end
  end
  initial begin
    value3 = 32'd3;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value3 <= 32'd3 + 32'(step);
    end
  end
  initial begin
    value4 = 32'd4;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value4 <= 32'd4 + 32'(step);
    end
  end
  initial begin
    value5 = 32'd5;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value5 <= 32'd5 + 32'(step);
    end
  end
  initial begin
    value6 = 32'd6;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value6 <= 32'd6 + 32'(step);
    end
  end
  initial begin
    value7 = 32'd7;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value7 <= 32'd7 + 32'(step);
    end
  end
  initial begin
    value8 = 32'd8;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value8 <= 32'd8 + 32'(step);
    end
  end
  initial begin
    value9 = 32'd9;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value9 <= 32'd9 + 32'(step);
    end
  end
  initial begin
    value10 = 32'd10;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value10 <= 32'd10 + 32'(step);
    end
  end
  initial begin
    value11 = 32'd11;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value11 <= 32'd11 + 32'(step);
    end
  end
  initial begin
    value12 = 32'd12;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value12 <= 32'd12 + 32'(step);
    end
  end
  initial begin
    value13 = 32'd13;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value13 <= 32'd13 + 32'(step);
    end
  end
  initial begin
    value14 = 32'd14;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value14 <= 32'd14 + 32'(step);
    end
  end
  initial begin
    value15 = 32'd15;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      value15 <= 32'd15 + 32'(step);
    end
  end
  initial begin
    #1;
    for (int step = 1; step <= 8; ++step) begin
      #2;
      expected = 0;
      for (int i = 0; i < 16; ++i) expected += (i + step) * (i + 1);
      if (checksum !== 32'(expected)) $stop;
      if (value0 !== 32'd0 + 32'(step)) $stop;
      if (value1 !== 32'd1 + 32'(step)) $stop;
      if (value2 !== 32'd2 + 32'(step)) $stop;
      if (value3 !== 32'd3 + 32'(step)) $stop;
      if (value4 !== 32'd4 + 32'(step)) $stop;
      if (value5 !== 32'd5 + 32'(step)) $stop;
      if (value6 !== 32'd6 + 32'(step)) $stop;
      if (value7 !== 32'd7 + 32'(step)) $stop;
      if (value8 !== 32'd8 + 32'(step)) $stop;
      if (value9 !== 32'd9 + 32'(step)) $stop;
      if (value10 !== 32'd10 + 32'(step)) $stop;
      if (value11 !== 32'd11 + 32'(step)) $stop;
      if (value12 !== 32'd12 + 32'(step)) $stop;
      if (value13 !== 32'd13 + 32'(step)) $stop;
      if (value14 !== 32'd14 + 32'(step)) $stop;
      if (value15 !== 32'd15 + 32'(step)) $stop;
    end
    if (ticks != 17) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
