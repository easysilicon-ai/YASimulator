// DESCRIPTION: Verilator: Four-state $value$plusargs output
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
`define checkh(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got='h%0x exp='h%0x\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

class holder;
  logic [7:0] value;
endclass

module t;
  logic [7:0] hex_value;
  logic [31:0] bin_value;
  logic [31:0] oct_value;
  logic [31:0] dec_value;
  logic [31:0] dec_x_value;
  logic [31:0] dec_z_value;
  logic [95:0] wide_value;
  logic [7:0] array_value[2];
  logic [7:0] missing_value;
  int unsigned array_index;
  holder object;
  int result;

  initial begin
    object = new;
    result = $test$plusargs("TESTPLUS");
    `checkd(result, 1);
    result = $test$plusargs("MISSING_TESTPLUS");
    `checkd(result, 0);

    hex_value = '0;
    result = $value$plusargs("HEX=%h", hex_value);
    `checkd(result, 1);
    `checkh(hex_value, 8'haX);

    bin_value = '0;
    result = $value$plusargs("BIN=%b", bin_value);
    `checkd(result, 1);
    `checkh(bin_value, 32'b10xz_01zz);

    oct_value = '0;
    result = $value$plusargs("OCT=%o", oct_value);
    `checkd(result, 1);
    `checkh(oct_value, 32'b111_xxx_zzz);

    dec_value = 'x;
    result = $value$plusargs("DEC=%d", dec_value);
    `checkd(result, 1);
    `checkh(dec_value, 32'd42);

    dec_x_value = '0;
    result = $value$plusargs("DECX=%d", dec_x_value);
    `checkd(result, 1);
    `checkh(dec_x_value, 32'hxxxx_xxxx);

    dec_z_value = '0;
    result = $value$plusargs("DECZ=%d", dec_z_value);
    `checkd(result, 1);
    `checkh(dec_z_value, 32'hzzzz_zzzz);

    array_value[0] = 'x;
    array_value[1] = 'z;
    array_index = 1;
    result = $value$plusargs("ARRAY=%h", array_value[array_index]);
    `checkd(result, 1);
    `checkh(array_value[0], 8'hxx);
    `checkh(array_value[1], 8'haX);

    array_index = 3;
    result = $value$plusargs("ARRAY=%h", array_value[array_index]);
    `checkd(result, 1);
    `checkh(array_value[0], 8'hxx);
    `checkh(array_value[1], 8'haX);

    object.value = '0;
    result = $value$plusargs("MEMBER=%h", object.value);
    `checkd(result, 1);
    `checkh(object.value, 8'hzX);

    wide_value = '0;
    result = $value$plusargs("WIDE=%h", wide_value);
    `checkd(result, 1);
    `checkh(wide_value, 96'h12345678_xxxxxxxx_zzzzzzzz);

    missing_value = 'z;
    result = $value$plusargs("MISSING=%h", missing_value);
    `checkd(result, 0);
    `checkh(missing_value, 8'hzz);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
