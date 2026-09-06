// DESCRIPTION: Verilator: Four-state multi-driver performance workload
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module bus_group #(
    parameter int WIDTH = 8,
    parameter int DRIVERS = 1
) (
    input  logic [2047:0] drive_i,
    input  bit   [  15:0] enable_i,
    output logic [WIDTH-1:0] result_o
);
  tri logic [WIDTH-1:0] resolved;

  for (genvar driver = 0; driver < DRIVERS; ++driver) begin : gen_driver
    assign resolved = enable_i[driver] ? drive_i[driver*128+:WIDTH] : 'z;
  end
  assign result_o = resolved;
endmodule

module t (
    input bit [15:0] enable_i,
    input logic [2047:0] drive_i,
    output logic [7:0] result_8_1,
    output logic [7:0] result_8_2,
    output logic [7:0] result_8_4,
    output logic [7:0] result_8_16,
    output logic [31:0] result_32_1,
    output logic [31:0] result_32_2,
    output logic [31:0] result_32_4,
    output logic [31:0] result_32_16,
    output logic [127:0] result_128_1,
    output logic [127:0] result_128_2,
    output logic [127:0] result_128_4,
    output logic [127:0] result_128_16
);
  bus_group #(.WIDTH(8), .DRIVERS(1)) bus_8_1 (.*, .result_o(result_8_1));
  bus_group #(.WIDTH(8), .DRIVERS(2)) bus_8_2 (.*, .result_o(result_8_2));
  bus_group #(.WIDTH(8), .DRIVERS(4)) bus_8_4 (.*, .result_o(result_8_4));
  bus_group #(.WIDTH(8), .DRIVERS(16)) bus_8_16 (.*, .result_o(result_8_16));
  bus_group #(.WIDTH(32), .DRIVERS(1)) bus_32_1 (.*, .result_o(result_32_1));
  bus_group #(.WIDTH(32), .DRIVERS(2)) bus_32_2 (.*, .result_o(result_32_2));
  bus_group #(.WIDTH(32), .DRIVERS(4)) bus_32_4 (.*, .result_o(result_32_4));
  bus_group #(.WIDTH(32), .DRIVERS(16)) bus_32_16 (.*, .result_o(result_32_16));
  bus_group #(.WIDTH(128), .DRIVERS(1)) bus_128_1 (.*, .result_o(result_128_1));
  bus_group #(.WIDTH(128), .DRIVERS(2)) bus_128_2 (.*, .result_o(result_128_2));
  bus_group #(.WIDTH(128), .DRIVERS(4)) bus_128_4 (.*, .result_o(result_128_4));
  bus_group #(.WIDTH(128), .DRIVERS(16)) bus_128_16 (.*, .result_o(result_128_16));
endmodule
