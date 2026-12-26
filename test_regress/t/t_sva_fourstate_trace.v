// DESCRIPTION: Verilator: Four-state VCD tracing, including B-only changes
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define STRINGIFY(x) `"x`"

module t;
  logic scalar;
  logic [4:0] vector;
  logic [64:0] wide;

  // Only the first instance sees X and Z on its input.
  sub a (scalar);
  sub b (vector[2]);

  initial begin
    $dumpfile(`STRINGIFY(`TEST_DUMPFILE));
    $dumpvars;

    scalar = 1'b0;
    vector = 5'b10001;
    wide = '0;
    #1;

    // 0 -> Z changes only the B plane in the canonical A/B representation.
    scalar = 1'bz;
    vector = 5'b1z0x1;
    wide = {1'bz, 63'b0, 1'bx};
    #1;

    scalar = 1'bx;
    vector = 5'b1x0z1;
    wide = {1'bx, 63'b0, 1'bz};
    #1;

    // X -> 1 also changes only the B plane.
    scalar = 1'b1;
    vector = 5'b10101;
    wide = {1'b1, 63'b0, 1'b1};
    #1;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule

module sub (
    input logic d
);
  // verilator no_inline_module
  logic [6:0] words[3:1];
  logic [64:0] wide_words[0:1];
  logic [2:0] pairs[1:0][2:3];

  always_comb begin
    words[3] = {d, 6'b0011zx};
    words[2] = {6'b001101, d};
    words[1] = {4'bzx10, d, 2'b10};
    wide_words[0] = {61'b0, d, 3'b0xz};
    wide_words[1] = {d, 64'h5555_9999_aaaa_0000};
    pairs[0][2] = {2'bx0, d};
    pairs[0][3] = {d, 2'b1x};
    pairs[1][2] = {d, 2'b10};
    pairs[1][3] = {d, 2'bxz};
  end
endmodule
