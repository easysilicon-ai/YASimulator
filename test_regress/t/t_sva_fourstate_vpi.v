// DESCRIPTION: Verilator: Four-state VPI value and mask access
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

import "DPI-C" context function int mon_check(input int phase);

module t;
  int status;
  logic [3:0] value /* verilator public_flat_rw */ = 4'b10xz;
  logic scalar /* verilator public_flat_rw */ = 1'bx;
  logic mask_only /* verilator public_flat_rw */ = 1'bx;
  logic [3:0] bin_value /* verilator public_flat_rw */ = 4'b0;
  logic [3:0] mem [0:1] /* verilator public_flat_rw */;
  logic [39:0] wide /* verilator public_flat_rw */ = 40'b0;

  initial begin
    mem[0] = 4'b0;
    mem[1] = 4'b0;
    #1;
    status = mon_check(0);
    if (status != 0) $fatal(1, "phase 0 VPI check failed at C++ line %0d", status);
    assert (value === 4'bz01z);
    assert (scalar === 1'bz);
    assert (bin_value === 4'bx1z0);
    assert (mem[1] === 4'bx0z1);
    assert ($countbits(wide, 'x) == 2);
    assert ($countbits(wide, 'z) == 2);

    #1 begin
      value[0] = 1'bz;
      mask_only = 1'bz;
    end
    #1;
    status = mon_check(1);
    if (status != 0) $fatal(1, "phase 1 VPI check failed at C++ line %0d", status);
    assert (value === 4'b0101);
    assert (bin_value === 4'bxzzz);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
