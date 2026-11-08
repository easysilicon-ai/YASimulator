// DESCRIPTION: Verilator: Hierarchical module event fired from a task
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

  always @(source.packet_created) ->packet_forwarded;

  task fire_packet();
    source.fire_packet();
  endtask
endmodule

module t;
  EventRelay relay();
  int source_hits = 0;
  int relay_hits = 0;

  always @(relay.source.packet_created) ++source_hits;
  always @(relay.packet_forwarded) ++relay_hits;

  initial begin
    #1 relay.fire_packet();
    #1;
    `checkd(source_hits, 1);
    `checkd(relay_hits, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
