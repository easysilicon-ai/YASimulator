// DESCRIPTION: Verilator: Inherited array elements register before the first solver call
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class Base;
  rand int data[];
  constraint base_rule { data.size() == 3; }
endclass

class EarlierSibling extends Base;
  constraint rule { data[0] == 2; }
endclass

class Packet extends Base;
  rand int field;
  constraint rule { data[0] == 7; }
endclass

class FixedBase;
  rand int data[];
  rand int marker;
  constraint marker_rule { marker == 1; }
  function new();
    data = new[3];
  endfunction
endclass

class FixedFirst extends FixedBase;
  constraint rule { data[0] == 4; }
endclass

class FixedSecond extends FixedBase;
  constraint rule { data[0] == 8; }
endclass

module t;
  Packet packet;
  EarlierSibling sibling;
  FixedFirst fixed_first;
  FixedSecond fixed_second;
  initial begin
    sibling = new;
    `checkh(sibling.randomize(), 1);
    `checkh(sibling.data.size(), 3);
    `checkh(sibling.data[0], 2);
    packet = new;
    `checkh(packet.randomize() with { field == 9; }, 1);
    `checkh(packet.data.size(), 3);
    `checkh(packet.data[0], 7);
    `checkh(packet.field, 9);
    fixed_first = new;
    fixed_second = new;
    `checkh(fixed_first.randomize(), 1);
    `checkh(fixed_first.data[0], 4);
    `checkh(fixed_second.randomize() with { data.size() == 3; }, 1);
    `checkh(fixed_second.data[0], 8);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
