// DESCRIPTION: Verilator: Explicit bit value-change event control does not fire at initialization
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit watched;
  bit armed;
  int fires;

  always @(watched) begin
    ++fires;
    if (!armed) $stop;
  end

  initial begin
    #1;
    if (fires != 0) $stop;
    armed = 1;
    watched = 1;
    #1;
    if (fires != 1) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
