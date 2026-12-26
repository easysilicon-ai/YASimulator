// DESCRIPTION: Verilator: Observe OpenNoC RNI traffic at the DUT boundary
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// The supplied TB leaves the AXI response IDs, read data and status ports open.
// Observe them at the DUT with the same widths as the tb_rni configuration.
module rni_monitor (
    input logic CLK,
    input logic RST,
    input logic ARVALID0,
    input logic ARREADY0,
    input logic AWVALID0,
    input logic AWREADY0,
    input logic WVALID0,
    input logic WREADY0,
    input logic WLAST0,
    input logic BVALID0,
    input logic BREADY0,
    input logic RVALID0,
    input logic RREADY0,
    input logic RLAST0,
    input logic [7:0] ARLEN0,
    input logic [7:0] AWLEN0,
    input logic [10:0] ARID0,
    input logic [10:0] AWID0,
    input logic [10:0] RID0,
    input logic [10:0] BID0,
    input logic [43:0] ARADDR0,
    input logic [43:0] AWADDR0,
    input logic [2:0] ARSIZE0,
    input logic [2:0] AWSIZE0,
    input logic [1:0] ARBURST0,
    input logic [1:0] AWBURST0,
    input logic [1:0] RRESP0,
    input logic [1:0] BRESP0,
    input logic [127:0] WDATA0,
    input logic [127:0] RDATA0,
    input logic [15:0] WSTRB0,
    input logic TXREQFLITV,
    input logic TXRSPFLITV,
    input logic TXDATFLITV,
    input logic RXRSPFLITV,
    input logic RXDATFLITV,
    input logic [142:0] TXREQFLIT,
    input logic [72:0] TXRSPFLIT,
    input logic [72:0] RXRSPFLIT,
    input logic [381:0] TXDATFLIT,
    input logic [381:0] RXDATFLIT
);
  int unsigned cycle = 0;

  always @(posedge CLK) begin
    ++cycle;
    if (!RST) begin
      if (ARVALID0 && ARREADY0)
        $display("NOC %0d AR %0d %0d %b", cycle, ARID0, ARLEN0, {ARADDR0, ARSIZE0, ARBURST0});
      if (AWVALID0 && AWREADY0)
        $display("NOC %0d AW %0d %0d %b", cycle, AWID0, AWLEN0, {AWADDR0, AWSIZE0, AWBURST0});
      if (WVALID0 && WREADY0) $display("NOC %0d W %0d %b", cycle, WLAST0, {WSTRB0, WDATA0});
      if (BVALID0 && BREADY0) $display("NOC %0d B %0d %0d", cycle, BID0, BRESP0);
      if (RVALID0 && RREADY0)
        $display("NOC %0d R %0d %0d %0d %b", cycle, RID0, RRESP0, RLAST0, RDATA0);
      if (TXREQFLITV) $display("NOC %0d TXREQ %b", cycle, TXREQFLIT);
      if (TXRSPFLITV) $display("NOC %0d TXRSP %b", cycle, TXRSPFLIT);
      if (TXDATFLITV) $display("NOC %0d TXDAT %b", cycle, TXDATFLIT);
      if (RXRSPFLITV) $display("NOC %0d RXRSP %b", cycle, RXRSPFLIT);
      if (RXDATFLITV) $display("NOC %0d RXDAT %b", cycle, RXDATFLIT);
    end
  end
endmodule

bind rni rni_monitor yas_monitor (.*);
