// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%h exp=%h\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

interface MemberNbaIf;
  logic [7:0] value;
endinterface

class Cls;
  int value;
  logic [64:0] payload = '0;

  task schedule(int next_value);
    value <= next_value;
  endtask
endclass

class Config;
  virtual MemberNbaIf target;
endclass

module t;
  MemberNbaIf first_if();
  MemberNbaIf second_if();
  Cls a;
  Cls b;
  Config cfg;
  Cls items[3];
  int receiver_calls = 0;
  int offset_calls = 0;
  int offset = 17;

  function automatic Cls get_item(input int index);
    ++receiver_calls;
    return items[index];
  endfunction

  function automatic int get_offset();
    ++offset_calls;
    return offset;
  endfunction

  initial begin
    Cls original;
    logic [64:0] pattern;
    a = new;
    b = new;
    a.value = 11;
    b.value = 22;

    a.schedule(101);
    b.schedule(202);
    if (a.value != 11) $stop;
    if (b.value != 22) $stop;

    #1;
    if (a.value != 101) $stop;
    if (b.value != 202) $stop;

    a.value <= 303;
    b.value <= 404;
    if (a.value != 101) $stop;
    if (b.value != 202) $stop;

    #1;
    if (a.value != 303) $stop;
    if (b.value != 404) $stop;

    {a.value, b.value} <= {32'd405, 32'd406};
    if (a.value != 303) $stop;
    if (b.value != 404) $stop;

    #1;
    if (a.value != 405) $stop;
    if (b.value != 406) $stop;

    for (int i = 0; i < 3; ++i) begin
      items[i] = new;
      items[i].value = i;
    end
    for (int i = 0; i < 3; ++i) begin
      get_item(i).value <= 500 + i;
    end
    `checkh(receiver_calls, 3);
    for (int i = 0; i < 3; ++i) `checkh(items[i].value, i);
    original = items[1];
    items[1] = new;
    items[1].value = 999;
    #1;
    `checkh(items[0].value, 500);
    `checkh(original.value, 501);
    `checkh(items[1].value, 999);
    `checkh(items[2].value, 502);

    pattern = 65'h1_12345678_9abcdef0;
`ifdef FOURSTATE
    pattern[36:29] = 8'b10xz01zx;
`endif
    receiver_calls = 0;
    get_item(0).payload <= #2 pattern;
    get_item(2).payload[get_offset() +: 33] <= #2 pattern[32:0];
    `checkh(receiver_calls, 2);
    `checkh(offset_calls, 1);
    original = items[0];
    items[0] = new;
    offset = 0;
    #1;
    `checkh(original.payload, 0);
    `checkh(items[2].payload, 0);
    #2;
    `checkh(original.payload, pattern);
    `checkh(items[0].payload, 0);
    `checkh(items[2].payload[17 +: 33], pattern[32:0]);
    `checkh(items[2].payload[16:0], 0);

    cfg = new;
    cfg.target = first_if;
    first_if.value = 8'h11;
    second_if.value = 8'h22;
    cfg.target.value <= 8'h77;
    cfg.target = second_if;
    `checkh(first_if.value, 8'h11);
    `checkh(second_if.value, 8'h22);
    #1;
    `checkh(first_if.value, 8'h77);
    `checkh(second_if.value, 8'h22);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
