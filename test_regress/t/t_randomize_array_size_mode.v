// DESCRIPTION: Verilator: Frozen array size constraints stay fixed
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class Packet;
  rand int data[];
  constraint rule { data.size() == 3; }
endclass

class InlinePacket;
  rand int data[];
endclass

class QueuePacket;
  rand int data[$];
  constraint rule { data.size() == 3; }
endclass

class StaticPacket;
  static rand int data[];
  constraint rule { data.size() == 3; }
endclass

class CallbackPacket extends Packet;
  function void pre_randomize();
    data = new[4];
    data.rand_mode(0);
  endfunction
endclass

module t;
  Packet packet;
  InlinePacket inline_packet;
  QueuePacket queue_packet;
  StaticPacket static_packet;
  CallbackPacket callback_packet;
  initial begin
    packet = new;
    packet.data = new[2];
    packet.data.rand_mode(0);
    `checkh(packet.randomize(), 0);
    `checkh(packet.data.size(), 2);
    packet.data.rand_mode(1);
    `checkh(packet.randomize(), 1);
    `checkh(packet.data.size(), 3);
    packet.data = '{11, 22, 33};
    packet.data.rand_mode(0);
    `checkh(packet.randomize(), 1);
    `checkh((packet.data == '{11, 22, 33}), 1);

    inline_packet = new;
    inline_packet.data = '{11, 22};
    inline_packet.data.rand_mode(0);
    `checkh(inline_packet.randomize() with { data.size() == 2; }, 1);
    `checkh((inline_packet.data == '{11, 22}), 1);
    `checkh(inline_packet.randomize() with { data.size() == 3; }, 0);
    `checkh((inline_packet.data == '{11, 22}), 1);
    inline_packet.data.rand_mode(1);
    `checkh(inline_packet.randomize() with { data.size() == 3; }, 1);
    `checkh(inline_packet.data.size(), 3);

    queue_packet = new;
    queue_packet.data = '{11, 22};
    queue_packet.data.rand_mode(0);
    `checkh(queue_packet.randomize(), 0);
    `checkh((queue_packet.data == '{11, 22}), 1);
    queue_packet.data.rand_mode(1);
    `checkh(queue_packet.randomize(), 1);
    `checkh(queue_packet.data.size(), 3);

    static_packet = new;
    static_packet.data = '{11, 22};
    static_packet.data.rand_mode(0);
    `checkh(static_packet.randomize(), 0);
    `checkh((static_packet.data == '{11, 22}), 1);
    static_packet.data.rand_mode(1);
    `checkh(static_packet.randomize(), 1);
    `checkh(static_packet.data.size(), 3);

    callback_packet = new;
    `checkh(callback_packet.randomize(), 0);
    `checkh(callback_packet.data.size(), 4);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
