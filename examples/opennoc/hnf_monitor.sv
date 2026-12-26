// DESCRIPTION: Verilator: Observe OpenNoC HNF flits at the DUT boundary
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Widths follow the parameterization in OpenNoC's tb_hnf.
module hnf_monitor (
    input logic CLK,
    input logic RST,
    input logic RXREQFLITV,
    input logic RXRSPFLITV,
    input logic RXDATFLITV,
    input logic TXREQFLITV,
    input logic TXRSPFLITV,
    input logic TXDATFLITV,
    input logic TXSNPFLITV,
    input logic [130:0] RXREQFLIT,
    input logic [130:0] TXREQFLIT,
    input logic [64:0] RXRSPFLIT,
    input logic [64:0] TXRSPFLIT,
    input logic [369:0] RXDATFLIT,
    input logic [369:0] TXDATFLIT,
    input logic [98:0] TXSNPFLIT
);
  int unsigned cycle = 0;

  always @(posedge CLK) begin
    ++cycle;
    if (!RST) begin
      if (RXREQFLITV) $display("NOC %0d RXREQ %b", cycle, RXREQFLIT);
      if (RXRSPFLITV) $display("NOC %0d RXRSP %b", cycle, RXRSPFLIT);
      if (RXDATFLITV) $display("NOC %0d RXDAT %b", cycle, RXDATFLIT);
      if (TXREQFLITV) $display("NOC %0d TXREQ %b", cycle, TXREQFLIT);
      if (TXRSPFLITV) $display("NOC %0d TXRSP %b", cycle, TXRSPFLIT);
      if (TXDATFLITV) $display("NOC %0d TXDAT %b", cycle, TXDATFLIT);
      if (TXSNPFLITV) $display("NOC %0d TXSNP %b", cycle, TXSNPFLIT);
    end
  end
endmodule

bind hnf hnf_monitor yas_monitor (.*);
