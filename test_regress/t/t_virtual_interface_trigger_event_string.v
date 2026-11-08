// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

interface trigger_if;
  string message;
  event notification;
  event unused_notification;
endinterface

module t;
  trigger_if intf();
  virtual trigger_if vif = intf;
  int message_changes = 0;
  int notifications = 0;
  int initial_message_changes;

  always @(intf.message) ++message_changes;
  always @(vif.notification) ++notifications;

  initial begin
    #1;
    initial_message_changes = message_changes;
    vif.message = "first";
    ->vif.notification;
    ->vif.unused_notification;
    #1;
    if (message_changes != initial_message_changes + 1) $stop;
    if (notifications != 1) $stop;

    vif.message = "second";
    ->vif.notification;
    #1;
    if (message_changes != initial_message_changes + 2) $stop;
    if (notifications != 2) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
