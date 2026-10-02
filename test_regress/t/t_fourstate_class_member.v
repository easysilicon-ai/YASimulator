// DESCRIPTION: Verilator: Four-state dynamic writes to packed class members
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got='h%0x exp='h%0x\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

class packer;
  logic [32767:0] bits;
  bit signed [32767:0] twostate_bits;
  int index_calls = 0;

  function int impure_index(input int index);
    index_calls++;
    return index;
  endfunction

  function void put_bits(ref bit bitstream[]);
    for (int i = 0; i < bitstream.size(); i++) bits[i] = bitstream[i];
  endfunction

  function void put_byte(input bit [7:0] value, input int index);
    bits[index +: 8] = value;
  endfunction

  function void put_twostate_bits(ref bit bitstream[]);
    for (int i = 0; i < bitstream.size(); i++) twostate_bits[i] = bitstream[i];
  endfunction

  function void put_twostate_byte(input bit [7:0] value, input int index);
    twostate_bits[index +: 8] = value;
  endfunction

  function void put_twostate_byte_impure(input bit [7:0] value, input int index);
    twostate_bits[impure_index(index) +: 8] = value;
  endfunction

  function void put_twostate_byte_unknown(input bit [7:0] value,
                                          input logic [14:0] index);
    twostate_bits[index +: 8] = value;
  endfunction
endclass

module t;
  initial begin
    packer obj;
    bit stream[];
    obj = new;
    stream = new[3];
    stream = '{1'b1, 1'b0, 1'b1};
    obj.bits = 'x;
    obj.put_bits(stream);
    obj.put_byte(8'h69, 33);
    obj.put_twostate_bits(stream);
    obj.put_twostate_byte(8'h96, 33);
    obj.put_twostate_byte_impure(8'ha5, 73);
    `checkh(obj.bits[2:0], 3'b101);
    `checkh(obj.bits[40:33], 8'h69);
    `checkh(obj.twostate_bits[2:0], 3'b101);
    `checkh(obj.twostate_bits[40:33], 8'h96);
    `checkh(obj.twostate_bits[80:73], 8'ha5);
    `checkh(obj.index_calls, 1);

    obj.twostate_bits[32767:32752] = 16'h1234;
    obj.put_twostate_byte(8'hff, 32764);
    `checkh(obj.twostate_bits[32767:32752], 16'h1234);
    obj.put_twostate_byte_unknown(8'hff, 15'hxxxx);
    `checkh(obj.twostate_bits[32767:32752], 16'h1234);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
