// DESCRIPTION: Verilator: Null handles across intra-assignment delays
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class item;
  int value;
endclass

class monitor;
  item obj;
  event original;
  event alias_event;
  int hits = 0;

  task automatic check_event(input event ev = null);
    if (ev != null) begin
      -> ev;
      ++hits;
    end
  endtask

  task check_delays;
    obj = new;
    obj = #1 null;
    if (obj != null) $stop;
    obj = new;
    obj <= #1 null;
    if (obj == null) $stop;
    #2;
    if (obj != null) $stop;
  endtask

  task check_events;
    check_event();
    check_event(null);
    if (hits != 0) $stop;
    alias_event = original;
    check_event(alias_event);
    if (!original.triggered || hits != 1) $stop;
    alias_event = null;
    check_event(alias_event);
    if (hits != 1) $stop;
    #1;
    -> alias_event;
    if (original.triggered) $stop;
  endtask
endclass

module t;
  item obj;
  monitor mon;

  initial begin
    obj = new;
    obj = #1 null;
    if (obj != null) $stop;
    mon = new;
    mon.check_delays();
    mon.check_events();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
