// DESCRIPTION: Verilator: Four-state known-value performance workload
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input bit clk,
    input bit rst,
    input bit [5:0] addr_i,
    input logic [256:0] data_i,
    output logic [256:0] data_o
);
  logic [256:0] stage0;
  logic [256:0] stage1;
  logic [256:0] stage2;
  logic [256:0] stage3;
  logic [256:0] mem[64];

  always_ff @(posedge clk) begin
    if (rst) begin
      stage0 <= '0;
      stage1 <= '0;
      stage2 <= '0;
      stage3 <= '0;
      for (int i = 0; i < 64; ++i) mem[i] <= '0;
    end else begin
      stage0 <= {data_i[127:0], data_i[256:128]}
                ^ 257'h1_13579bdf_2468ace0_0fedcba9_87654321_55aa55aa_aa55aa55_01234567_89abcdef;
      stage1 <= (stage0 << 7) | (stage0 >> 250);
      stage2 <= stage1 + 257'h1_00000000_00000000_00000000_00000000_00000000_00000000_00000000_00000001;
      stage3 <= stage2 ^ mem[addr_i];
      mem[addr_i] <= stage3 + data_i;
    end
  end

  always_comb data_o = stage3 ^ mem[addr_i] ^ data_i;
endmodule
