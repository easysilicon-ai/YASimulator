// DESCRIPTION: Verilator: Associative array defaults and side effects with X/Z keys
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%h exp=%h\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  typedef bit [6:0] bits_t[logic [16:0]];
  typedef enum logic [16:0] {ZERO = 0, ONE = 1, FINAL = 65537} sparse_t;
  typedef enum logic [68:0] {WZERO = 0, WONE = 1, WFINAL = 69'h10000000000000000} wide_t;

  class Holder;
    bits_t data = '{default: 7'h2a};
  endclass

  bits_t two = '{default: 7'h12};
  logic [6:0] four[logic [16:0]] = '{default: 7'b1x0z101};
  string text[logic [16:0]] = '{default: "missing"};
  logic [16:0] key;
  logic [68:0] wide_key;
  sparse_t value = ONE;
  wide_t wide_value = WONE;
  int key_calls = 0;
  int rhs_calls = 0;
  int receiver_calls = 0;
  Holder holder;

  function automatic logic [16:0] get_key();
    ++key_calls;
    return key;
  endfunction

  function automatic logic [6:0] get_rhs();
    ++rhs_calls;
    return 7'b1z0x110;
  endfunction

  function automatic Holder get_holder();
    ++receiver_calls;
    return holder;
  endfunction

  initial begin
    bit [6:0] result;
    bit skip;
    holder = new;
    two[0] = 7'h55;
    four[0] = 7'h66;
    text[0] = "zero";
    holder.data[0] = 7'h33;
    for (int step = 0; step < 2; ++step) begin
      #1;
      key = step == 0 ? 'x : 'z;
      wide_key = step == 0 ? 'x : 'z;
      `checkh(two[key], 7'h12);
      `checkh(four[key], 7'b1x0z101);
      `checkh(text[key] == "missing", 1'b1);
      `checkh($cast(value, key), 0);
      `checkh(value, ONE);
      `checkh($cast(wide_value, wide_key), 0);
      `checkh(wide_value, WONE);

      result = get_holder().data[get_key()];
      `checkh(result, 7'h2a);
      `checkh(key_calls, step * 3 + 1);
      `checkh(receiver_calls, step + 1);

      two[get_key()] = get_rhs();
      four[get_key()] = get_rhs();
      `checkh(key_calls, step * 3 + 3);
      `checkh(rhs_calls, step * 2 + 2);
      `checkh(two[0], 7'h55);
      `checkh(four[0], 7'h66);
      `checkh(two.size(), 1);
      `checkh(four.size(), 1);
      skip = 0 && (two[get_key()] != 0);
      `checkh(skip, 0);
      `checkh(key_calls, step * 3 + 3);
    end
    key = 17'h1;
    two[get_key()] = get_rhs();
    four[get_key()] = get_rhs();
    `checkh(two[1], 7'b1000110);
    `checkh(four[1], 7'b1z0x110);
    `checkh(two.size(), 2);
    `checkh(four.size(), 2);
    `checkh(key_calls, 8);
    `checkh(rhs_calls, 6);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
