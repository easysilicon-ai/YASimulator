// DESCRIPTION: Verilator: Repeated event shared by static and one-shot dynamic controls
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module EventSource;
  event packet_created;

  task fire_packet();
    ->packet_created;
  endtask
endmodule

module EventRelay;
  EventSource source();
  event packet_forwarded;
  int one_shot_hits = 0;

  always @(source.packet_created) ->packet_forwarded;

  initial begin
    @source.packet_created;
    ++one_shot_hits;
  end

  task fire_packet();
    source.fire_packet();
  endtask
endmodule

module t;
  EventRelay relay();
  event assigned_lhs;
  event assigned_rhs;
  int source_hits = 0;
  int relay_hits = 0;

  // Force assignable-event lowering. The listeners above must still observe
  // every firing after the unrelated one-shot waiter has completed.
  initial assigned_lhs = assigned_rhs;

  always @(relay.source.packet_created) ++source_hits;
  always @(relay.packet_forwarded) ++relay_hits;

  initial begin
    #1 relay.fire_packet();
    #1;
    `checkd(relay.one_shot_hits, 1);
    `checkd(source_hits, 1);
    `checkd(relay_hits, 1);
    relay.fire_packet();
    #1;
    `checkd(relay.one_shot_hits, 1);
    `checkd(source_hits, 2);
    `checkd(relay_hits, 2);
    relay.fire_packet();
    #1;
    `checkd(source_hits, 3);
    `checkd(relay_hits, 3);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
