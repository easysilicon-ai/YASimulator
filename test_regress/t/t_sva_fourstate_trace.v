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
