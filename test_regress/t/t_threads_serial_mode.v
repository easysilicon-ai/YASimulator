// DESCRIPTION: Verilator: Serial and parallel MTask dependency equivalence
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk,
    input reset,
    input [31:0] stimulus,
    output logic [31:0] checksum
);
  wire [31:0] first [8];
  wire [31:0] second [8];
  wire [31:0] third [8];

  for (genvar i = 0; i < 8; ++i) begin : lanes
    serial_lane a(clk, reset, stimulus ^ (32'h9e3779b9 * i), first[i]);
    serial_lane b(clk, reset, first[i] + first[(i + 1) % 8], second[i]);
    serial_lane c(clk, reset, second[i] ^ second[(i + 3) % 8], third[i]);
  end

  always_comb begin
    checksum = 0;
    for (int i = 0; i < 8; ++i) checksum += third[i] * (i + 1);
  end
endmodule

module serial_lane (
    input clk,
    input reset,
    input [31:0] value,
    output logic [31:0] result
);
  import "DPI-C" function void record_thread();
  always @(posedge clk) begin
    record_thread();
    if (reset) result <= 0;
    else result <= result * 32'd1664525 + value + 32'd1013904223;
  end
endmodule
