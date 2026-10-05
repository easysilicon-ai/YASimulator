// DESCRIPTION: Verilator: Four-state packed-struct member nonblocking assignments
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

typedef struct packed {
  logic fourstate;
  bit ping_p;
  bit ping_n;
  bit ack_p;
  bit ack_n;
} alert_rx_t;

interface alert_if(input logic clk);
  alert_rx_t alert_rx;
  logic [1:0] alert_tx = 2'b10;

  clocking receiver_cb @(posedge clk);
    input alert_tx;
    output alert_rx;
  endclocking
endinterface

class alert_driver;
  virtual alert_if vif;

  function new(virtual alert_if vif);
    this.vif = vif;
  endfunction

  task drive(bit ping_p, bit ping_n, bit ack_p, bit ack_n);
    repeat (2) @(vif.receiver_cb);
    vif.alert_rx.ping_p <= ping_p;
    vif.alert_rx.ping_n <= ping_n;
    vif.alert_rx.ack_p <= ack_p;
    vif.alert_rx.ack_n <= ack_n;
  endtask

  task initialize_alert();
    repeat (2) @(vif.receiver_cb);
    vif.alert_rx.ack_p <= 1'b0;
    vif.alert_rx.ack_n <= 1'b0;
    wait (vif.receiver_cb.alert_tx[1] == vif.receiver_cb.alert_tx[0]);
    repeat (2) @(vif.receiver_cb);
    vif.alert_rx.ack_n <= 1'b1;
    wait (vif.receiver_cb.alert_tx[1] != vif.receiver_cb.alert_tx[0]);
  endtask
endclass

module t;
  timeunit 1ns;
  timeprecision 1ps;

  logic clk = 1'b0;
  always #1ns clk = ~clk;

  alert_if intf (clk);
  alert_driver driver;

  always_ff @(posedge clk) begin
    if ({intf.alert_rx.ack_p, intf.alert_rx.ack_n} == 2'b00)
      intf.alert_tx <= 2'b00;
    else if ({intf.alert_rx.ack_p, intf.alert_rx.ack_n} == 2'b01)
      intf.alert_tx <= 2'b10;
  end

  initial begin
    intf.alert_rx = 'x;
    driver = new(intf);

    driver.drive(1'b0, 1'b1, 1'b0, 1'b1);
    #1ns;
    assert (intf.alert_rx.fourstate === 1'bx);
    assert (intf.alert_rx.ping_p === 1'b0);
    assert (intf.alert_rx.ping_n === 1'b1);
    assert (intf.alert_rx.ack_p === 1'b0);
    assert (intf.alert_rx.ack_n === 1'b1);

    driver.initialize_alert();
    #1ns;
    assert (intf.alert_rx.fourstate === 1'bx);
    assert (intf.alert_rx.ping_p === 1'b0);
    assert (intf.alert_rx.ping_n === 1'b1);
    assert (intf.alert_rx.ack_p === 1'b0);
    assert (intf.alert_rx.ack_n === 1'b1);
    assert (intf.alert_tx === 2'b10);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
