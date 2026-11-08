// DESCRIPTION: Verilator: Repeated hierarchical event relayed through a virtual interface
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

interface EventIf;
  bit packet_toggle;
endinterface

module EventBfm;
  event packet_created;

  initial begin
    @packet_created;
    forever #1;
  end

  task fire_packet();
    ->packet_created;
  endtask
endmodule

module EventWrapper(EventIf event_if);
  EventBfm bfm();

  always @(bfm.packet_created) event_if.packet_toggle = ~event_if.packet_toggle;
endmodule

class EventMonitor;
  virtual EventIf event_vif;
  event packet_seen;

  task run();
    forever begin
      @(event_vif.packet_toggle);
      ->packet_seen;
    end
  endtask
endclass

module t;
  EventIf event_if();
  EventWrapper wrapper(event_if);
  EventMonitor monitor;
  event assigned_lhs;
  event assigned_rhs;
  int monitor_hits = 0;

  // Force assignable-event lowering elsewhere in the design.
  initial assigned_lhs = assigned_rhs;

  initial begin
    monitor = new;
    monitor.event_vif = event_if;
    fork monitor.run();
    join_none
    repeat (3) begin
      fork
        begin
          @monitor.packet_seen;
          ++monitor_hits;
        end
        begin
          #1 wrapper.bfm.fire_packet();
        end
      join
    end
    `checkd(monitor_hits, 3);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
