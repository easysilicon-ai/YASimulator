// DESCRIPTION: Verilator: Delayed class member selects retain lvalue semantics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class Packet;
  logic [64:0] payload;
  logic [6:0] samples[3];

  function new();
    payload = '0;
    foreach (samples[i]) samples[i] = '0;
  endfunction
endclass

module t;
  Packet item;
  Packet original;
  logic [64:0] pattern;
  logic [64:0] expected;
  int receiver_calls = 0;
  int offset_calls = 0;
  int index_calls = 0;
  int rhs_calls = 0;
  int offset = 17;
  int index = 1;

  function automatic Packet get_item();
    ++receiver_calls;
    return item;
  endfunction

  function automatic int get_offset();
    ++offset_calls;
    return offset;
  endfunction

  function automatic int get_index();
    ++index_calls;
    return index;
  endfunction

  function automatic logic [32:0] get_payload();
    ++rhs_calls;
    return pattern[32:0];
  endfunction

  initial begin
    item = new;
    original = item;
    pattern = 65'h1_12345678_9abcdef0;
`ifdef FOURSTATE
    pattern[36:29] = 8'b10xz01zx;
`endif
    expected = '0;
    expected[17 +: 33] = pattern[32:0];
    get_item().payload[get_offset() +: 33] <= #2 get_payload();
    get_item().samples[get_index()] <= #2 7'h55;
    `checkh(receiver_calls, 2);
    `checkh(offset_calls, 1);
    `checkh(index_calls, 1);
    `checkh(rhs_calls, 1);
    item = new;
    offset = 0;
    index = 2;
    pattern = '0;
    #1;
    `checkh(original.payload, 0);
    `checkh(original.samples[1], 0);
    #2;
    `checkh(original.payload, expected);
    `checkh(original.samples[1], 7'h55);
    `checkh(original.samples[0], 0);
    `checkh(original.samples[2], 0);
    `checkh(item.payload, 0);

    offset = 80;
    index = 8;
    get_item().payload[get_offset() +: 33] <= #2 get_payload();
    get_item().samples[get_index()] <= #2 7'h7f;
    `checkh(receiver_calls, 4);
    `checkh(offset_calls, 2);
    `checkh(index_calls, 2);
    `checkh(rhs_calls, 2);
    offset = 0;
    index = 0;
    #3;
    `checkh(item.payload, 0);
    foreach (item.samples[i]) `checkh(item.samples[i], 0);
    `checkh(original.payload, expected);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
