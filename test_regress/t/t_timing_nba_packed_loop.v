// DESCRIPTION: Verilator: Timed packed-select NBAs retain every loop iteration
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

class bit_source #(
    int WIDTH = 130
);
  bit values[WIDTH];
  int index = 0;

  function new;
    foreach (values[i]) values[i] = (i % 5) == 1;
  endfunction

  function bit get_bit;
    get_bit = values[index];
    ++index;
  endfunction
endclass

module serializer #(
    int WIDTH = 130
) (
    input logic clk,
    input logic stall,
    output logic [WIDTH-1:0] data
);
  bit_source #(.WIDTH(WIDTH)) source = new;

  initial data = 'z;

  // The conditional event control makes this a timing coroutine, as in the
  // Ethernet serializer after timing dependencies are propagated into it.
  always @(posedge clk) begin
    for (int i = 0; i < WIDTH; ++i) data[i] <= source.get_bit();
    if (stall) @(negedge clk);
  end
endmodule

module t;
  localparam int WIDTH = 130;

  logic clk = 1'b0;
  logic stall = 1'b0;
  logic [WIDTH-1:0] expected;
  wand [WIDTH-1:0] bus;

  serializer #(.WIDTH(WIDTH)) serializer_i (
      .clk(clk),
      .stall(stall),
      .data(bus)
  );

  always #1 clk = ~clk;

  initial begin
    foreach (expected[i]) expected[i] = (i % 5) == 1;
    #1.1;
    if (serializer_i.data !== expected) begin
      $display("%%Error: child packed NBA result=%h expected=%h", serializer_i.data, expected);
      $stop;
    end
    if (bus !== expected) begin
      $display("%%Error: resolved packed NBA result=%h expected=%h", bus, expected);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
