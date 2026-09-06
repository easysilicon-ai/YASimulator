// DESCRIPTION: Verilator: Four-state event-network performance workload
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input bit clk,
    input bit arst_n,
    input logic [63:0] event_i,
    output logic [63:0] pos_parity_o,
    output logic [63:0] neg_parity_o,
    output logic [63:0] change_parity_o,
  output logic [255:0] derived_state_o
);
  logic [15:0] divider;

  always_ff @(posedge clk or negedge arst_n) begin
    if (!arst_n) divider <= '0;
    else divider <= divider + 16'd1;
  end

  for (genvar i = 0; i < 64; ++i) begin : g_event
    logic pos_parity;
    logic neg_parity;
    logic change_parity;

    always @(posedge event_i[i] or negedge arst_n) begin
      if (!arst_n) pos_parity <= 1'b0;
      else pos_parity <= ~pos_parity;
    end
    always @(negedge event_i[i] or negedge arst_n) begin
      if (!arst_n) neg_parity <= 1'b0;
      else neg_parity <= ~neg_parity;
    end
    always @(event_i[i] or negedge arst_n) begin
      if (!arst_n) change_parity <= 1'b0;
      else change_parity <= ~change_parity;
    end
    always_comb pos_parity_o[i] = pos_parity;
    always_comb neg_parity_o[i] = neg_parity;
    always_comb change_parity_o[i] = change_parity;
  end

  for (genvar i = 0; i < 8; ++i) begin : g_derived
    logic [31:0] derived_count;

    always_ff @(posedge divider[i] or negedge arst_n) begin
      if (!arst_n) derived_count <= '0;
      else derived_count <= derived_count + 32'(i + 1);
    end
    always_comb derived_state_o[i * 32+:32] = derived_count;
  end
endmodule
