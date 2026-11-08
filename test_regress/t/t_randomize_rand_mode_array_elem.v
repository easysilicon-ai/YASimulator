// DESCRIPTION: Verilator: rand_mode on fixed unpacked array elements
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-License-Identifier: CC0-1.0

class Packet;
  rand bit [31:0] values[4];
  bit [31:0] state[2];
endclass

module t;
  initial begin
    automatic Packet p = new;
    automatic bit changed = 0;
    p.values = '{11, 22, 33, 44};
    if (p.state[0].rand_mode() != 0) $stop;

    p.values[1].rand_mode(0);
    if (p.values[0].rand_mode() != 1) $stop;
    if (p.values[1].rand_mode() != 0) $stop;
    if (p.values[2].rand_mode() != 1) $stop;
    repeat (4) begin
      if (p.randomize() == 0) $stop;
      if (p.values[1] != 22) $stop;
      if (p.values[0] != 11 || p.values[2] != 33 || p.values[3] != 44) changed = 1;
    end
    if (!changed) $stop;

    p.values.rand_mode(0);
    foreach (p.values[i]) begin
      if (p.values[i].rand_mode() != 0) $stop;
    end
    p.values = '{101, 102, 103, 104};
    if (p.randomize() == 0) $stop;
    if (p.values != '{101, 102, 103, 104}) $stop;

    p.values[2].rand_mode(1);
    if (p.values[2].rand_mode() != 1) $stop;
    repeat (4) begin
      if (p.randomize() == 0) $stop;
      if (p.values[0] != 101 || p.values[1] != 102 || p.values[3] != 104) $stop;
      if (p.values[2] != 103) changed = 1;
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
