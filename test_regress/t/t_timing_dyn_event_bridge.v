// DESCRIPTION: Verilator: Dynamic event controls through an event-driven interface bridge
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface EventIf;
  logic packet_received = 0;
endinterface

module EventBridge(EventIf event_if);
  logic clk = 0;
  event map_to_scoreboard;
  int edge_count = 0;
  int bridge_count = 0;

  always #1 clk = ~clk;

  always @(clk) begin
    if (clk) begin
      ++edge_count;
      if (edge_count inside {2, 4, 6}) -> map_to_scoreboard;
    end
  end

  always @(map_to_scoreboard) begin
    ++bridge_count;
    event_if.packet_received = ~event_if.packet_received;
  end
endmodule

class CommonCollector;
  virtual EventIf vif;
  int hits = 0;

  function new(virtual EventIf vif_arg);
    vif = vif_arg;
  endfunction

  task run();
    forever begin
      @(vif.packet_received);
      ++hits;
    end
  endtask
endclass

class IndirectMonitor;
  CommonCollector common;
  int hits = 0;

  function new(CommonCollector common_arg);
    common = common_arg;
  endfunction

  task run();
    forever begin
      @(common.vif.packet_received);
      ++hits;
    end
  endtask
endclass

module t;
  EventIf event_if();
  EventBridge bridge(event_if);
  CommonCollector common;
  IndirectMonitor monitor;

  initial begin
    common = new(event_if);
    monitor = new(common);
    fork
      common.run();
      monitor.run();
    join_none
    #15;
    `checkd(bridge.bridge_count, 3);
    `checkd(common.hits, 3);
    `checkd(monitor.hits, 3);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
