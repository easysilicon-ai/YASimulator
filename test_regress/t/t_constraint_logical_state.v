// DESCRIPTION: Verilator: Evaluated logical constraint operands stay one bit
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class Packet;
  rand int opcode;
  rand bit result;
  int enabled;

  function int state_value();
    return enabled;
  endfunction

  constraint rule {
    opcode inside {[1:3]};
    (opcode == 2) || 0;
    1 && (opcode == 2);
    (opcode == 2) <-> 1;
    1 -> (opcode == 2);
    (opcode == 0) -> 0;
    !((opcode == 2) ? 0 : 1);
    1 || 0;
    (opcode == 2) || state_value();
    if ((opcode inside {1, 3}) || state_value()) result == 1;
    else result == 0;
  }
endclass

module t;
  Packet packet;
  initial begin
    packet = new;
    packet.enabled = 0;
    repeat (4) begin
      if (packet.randomize() != 1) $stop;
      if (packet.opcode != 2 || packet.result != 0) $stop;
    end
    packet.enabled = 256;
    repeat (4) begin
      if (packet.randomize() != 1) $stop;
      if (packet.result != 1) $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
