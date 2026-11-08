// DESCRIPTION: Verilator: Four-state interface through wrapper and inout module ports
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

interface ethernet_if;
  wire [639:0] rx_lane;
  wire [639:0] tx_lane;
endinterface

module lane_interconnect (
    inout wire [639:0] vip0_rx_lane,
    inout wire [639:0] vip0_tx_lane,
    inout wire [639:0] vip1_rx_lane,
    inout wire [639:0] vip1_tx_lane
);
  assign vip0_rx_lane = vip1_tx_lane;
  assign vip1_rx_lane = vip0_tx_lane;
endmodule

module lane_wrapper (
    ethernet_if agent1_if,
    ethernet_if agent0_if
);
  lane_interconnect u_interconnect (
      .vip0_rx_lane(agent0_if.rx_lane),
      .vip0_tx_lane(agent0_if.tx_lane),
      .vip1_rx_lane(agent1_if.rx_lane),
      .vip1_tx_lane(agent1_if.tx_lane)
  );
endmodule

module t;
  ethernet_if agent0_if ();
  ethernet_if agent1_if ();
  logic [639:0] agent0_tx;
  logic [639:0] agent1_tx;

  assign agent0_if.tx_lane = agent0_tx;
  assign agent1_if.tx_lane = agent1_tx;

  lane_wrapper wrapper (agent1_if, agent0_if);

  initial begin
    agent0_tx = 'z;
    agent1_tx = 'z;
    #1;
    `checkh(agent0_if.rx_lane, 640'hz);
    `checkh(agent1_if.rx_lane, 640'hz);

    agent0_tx = '0;
    agent0_tx[63:0] = 64'h0123_4567_89ab_cdef;
    agent1_tx = '0;
    agent1_tx[63:0] = 64'hfedc_ba98_7654_3210;
    #1;
    `checkh(agent0_if.rx_lane, agent1_tx);
    `checkh(agent1_if.rx_lane, agent0_tx);

    agent0_tx = 'z;
    agent0_tx[7:0] = 8'hx;
    #1;
    `checkh(agent1_if.rx_lane, agent0_tx);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
