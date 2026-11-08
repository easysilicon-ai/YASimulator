// DESCRIPTION: Verilator: Four-state tristate multiple interface instances
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

interface fourstate_bus;
  tri [7:0] data;
endinterface

module dual_driver (
    input logic enable_a,
    input logic enable_b,
    fourstate_bus bus_a,
    fourstate_bus bus_b
);
  assign bus_a.data = enable_a ? 8'h5a : 8'hzz;
  assign bus_b.data = enable_b ? 8'ha5 : 8'hzz;
endmodule

module t (/*AUTOARG*/);
  logic enable_a;
  logic enable_b;
  fourstate_bus bus_a();
  fourstate_bus bus_b();
  dual_driver driver(.*);

  initial begin
    enable_a = 0;
    enable_b = 0;
    #1;
    if (bus_a.data !== 8'hzz || bus_b.data !== 8'hzz) $stop;
    enable_a = 1;
    enable_b = 1;
    #1;
    if (bus_a.data !== 8'h5a || bus_b.data !== 8'ha5) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
