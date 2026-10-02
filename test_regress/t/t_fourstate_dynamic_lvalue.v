// DESCRIPTION: Verilator: Four-state dynamic lvalue selections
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

module t;
  logic [7:0] packed_value;
  logic [3:0] unpacked_value[4];
  logic [2:0] packed_index;
  logic [2:0] unpacked_index;

  initial begin
    packed_value = '0;
    packed_index = 1;
    packed_value[packed_index + 1 +: 3] = 3'bx1z;
    `checkh(packed_value, 8'b000x_1z00);

    unpacked_value[0] = '0;
    unpacked_value[1] = '0;
    unpacked_value[2] = '0;
    unpacked_value[3] = '0;
    unpacked_index = 1;
    unpacked_value[unpacked_index + 1] = 4'bx01z;
    `checkh(unpacked_value[2], 4'bx01z);

    packed_index = 'x;
    packed_value[packed_index + 1 +: 3] = 3'b111;
    `checkh(packed_value, 8'b000x_1z00);

    unpacked_index = 'x;
    unpacked_value[unpacked_index + 1] = 4'b1111;
    `checkh(unpacked_value[2], 4'bx01z);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
