// DESCRIPTION: Verilator: Four-state wait expression with logical and
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

typedef struct packed {
  logic ping_p;
  logic ping_n;
  logic ack_p;
  logic ack_n;
} alert_rx_t;

interface alert_if(input logic clk);
  alert_rx_t alert_rx_final = 4'b0101;

  clocking monitor_cb @(posedge clk);
    input alert_rx_final;
  endclocking
endinterface

class alert_monitor;
  virtual alert_if vif;
  bit active_ping = 1'b0;
  bit woke = 1'b0;
  bit woke_or = 1'b0;

  function new(virtual alert_if vif);
    this.vif = vif;
  endfunction

  task monitor_ping();
    bit old_ping_p = vif.monitor_cb.alert_rx_final.ping_p;
    wait (vif.monitor_cb.alert_rx_final.ping_p != old_ping_p && !active_ping);
    woke = 1'b1;
  endtask

  task monitor_ping_or();
    bit old_ping_p = vif.monitor_cb.alert_rx_final.ping_p;
    wait (vif.monitor_cb.alert_rx_final.ping_p != old_ping_p || active_ping);
    woke_or = 1'b1;
  endtask
endclass

module t;
  timeunit 1ns;
  timeprecision 1ps;

  logic clk = 1'b0;
  always #1ns clk = ~clk;

  alert_if intf (clk);
  alert_monitor monitor;

  initial begin
    monitor = new(intf);
    fork
      monitor.monitor_ping();
      monitor.monitor_ping_or();
      begin
        repeat (2) @(intf.monitor_cb);
        assert (!monitor.woke);
        assert (!monitor.woke_or);
        intf.alert_rx_final.ping_p = 1'b1;
        repeat (2) @(intf.monitor_cb);
        assert (monitor.woke);
        assert (monitor.woke_or);
      end
    join

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
