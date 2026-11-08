// DESCRIPTION: Verilator: Inherited dynamic sizes do not depend on class traversal order
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

typedef class ZBase;

class APacket extends ZBase;
  rand int length;
  function new();
    data.rand_mode(1);
  endfunction
  constraint rule { length inside {[1:4]}; data.size() == length; }
endclass

class ZBase;
  rand int data[];
  constraint base_rule { data.size() inside {[1:4]}; }
endclass

module t;
  APacket packet;
  int ok;
  ZBase base;
  initial begin
    packet = new;
    ok = packet.randomize();
    if (ok != 1 || packet.data.size() != packet.length) $stop;
    ok = packet.randomize() with { length == 3; };
    if (ok != 1) $stop;
    if (packet.length != 3 || packet.data.size() != 3) $stop;
    base = packet;
    ok = base.randomize();
    if (ok != 1 || packet.data.size() != packet.length) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
