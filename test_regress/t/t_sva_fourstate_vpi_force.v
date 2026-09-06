// DESCRIPTION: Verilator: Four-state VPI force and release
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

import "DPI-C" context function int force_check(input int phase);

module t;
  int status;
  logic [3:0] variable /* verilator public_flat_rw */ /* verilator forceable */ = 4'b0011;
  logic [3:0] driver = 4'b1010;
  wire [3:0] driven /* verilator public_flat_rw */ /* verilator forceable */ = driver;
  logic [3:0] mem [0:1] /* verilator public_flat_rw */ /* verilator forceable */;
  logic [39:0] wide /* verilator public_flat_rw */ /* verilator forceable */ = 40'h123456789a;

  initial begin
    mem[0] = 4'b1100;
    mem[1] = 4'b0011;
    #1;
    status = force_check(0);
    if (status != 0) $fatal(1, "phase 0 VPI force failed at C++ line %0d", status);
    assert (variable === 4'bx01z);
    assert (driven === 4'bz1x0);
    assert (mem[1] === 4'bx0z1);
    assert ($countbits(wide, 'x) == 2);
    assert ($countbits(wide, 'z) == 2);

    variable = 4'b1111;
    driver = 4'b0101;
    mem[1] = 4'b1111;
    wide = '0;
    #1;
    assert (variable === 4'bx01z);
    assert (driven === 4'bz1x0);
    assert (mem[1] === 4'bx0z1);
    assert ($countbits(wide, 'x) == 2);
    assert ($countbits(wide, 'z) == 2);

    status = force_check(1);
    if (status != 0) $fatal(1, "phase 1 VPI release failed at C++ line %0d", status);
    assert (variable === 4'bx01z);
    assert (driven === 4'b0101);
    assert (mem[1] === 4'bx0z1);
    assert ($countbits(wide, 'x) == 2);
    assert ($countbits(wide, 'z) == 2);

    variable = 4'b0110;
    mem[1] = 4'b0010;
    wide = 40'h55;
    #1;
    assert (variable === 4'b0110);
    assert (mem[1] === 4'b0010);
    assert (wide === 40'h55);
    status = force_check(2);
    if (status != 0) $fatal(1, "phase 2 VPI readback failed at C++ line %0d", status);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
