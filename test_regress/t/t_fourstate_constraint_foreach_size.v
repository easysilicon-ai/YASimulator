// DESCRIPTION: Verilator: Four-state constraint foreach size variable
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

class PacketBase;
  rand integer local_size;
endclass

class Packet extends PacketBase;
  rand byte payload[];

  constraint reasonable {
    payload.size() inside {[1:20]};
    local_size == payload.size();
    foreach (payload[i]) {
      if (i == local_size - 1) payload[i] == local_size;
    }
  }
endclass

module t (/*AUTOARG*/);
  Packet packet;

  initial begin
    packet = new;
    if (!packet.randomize()) $stop;
    if (packet.payload.size() != packet.local_size) $stop;
    if (packet.payload[packet.local_size - 1] != packet.local_size) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
