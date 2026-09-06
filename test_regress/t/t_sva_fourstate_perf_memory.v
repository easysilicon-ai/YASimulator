// DESCRIPTION: Verilator: Four-state fixed-memory performance workload
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input bit clk,
    input bit we_i,
    input bit [11:0] addr_i,
    input logic [256:0] data_i,
    output logic [7:0] rdata8_o,
    output logic [31:0] rdata32_o,
    output logic [64:0] rdata65_o,
    output logic [256:0] rdata257_o
);
  logic [7:0] mem8[16];
  logic [31:0] mem32[256];
  logic [64:0] mem65[1024];
  logic [256:0] mem257[4096];

  initial begin
    for (int i = 0; i < 16; ++i) mem8[i] = '0;
    for (int i = 0; i < 256; ++i) mem32[i] = '0;
    for (int i = 0; i < 1024; ++i) mem65[i] = '0;
    for (int i = 0; i < 4096; ++i) mem257[i] = '0;
  end

  always_ff @(posedge clk) begin
    if (we_i) begin
      mem8[addr_i[3:0]] <= data_i[7:0];
      mem32[addr_i[7:0]] <= data_i[31:0];
      mem65[addr_i[9:0]] <= data_i[64:0];
      mem257[addr_i] <= data_i;
    end
  end

  always_comb begin
    rdata8_o = mem8[addr_i[3:0]];
    rdata32_o = mem32[addr_i[7:0]];
    rdata65_o = mem65[addr_i[9:0]];
    rdata257_o = mem257[addr_i];
  end
endmodule
