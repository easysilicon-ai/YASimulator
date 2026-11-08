// DESCRIPTION: Verilator: Four-state arguments to random system functions
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [31:0] minimum;
  logic [31:0] maximum;
  logic [31:0] seed;
  logic [31:0] value;

  initial begin
    minimum = 3;
    maximum = 9;
    seed = 32'h1234;
    value = $urandom_range(maximum, minimum);
    if (value < minimum || value > maximum) $stop;
    value = $urandom(seed);
    value = $random(seed);
    if ($isunknown(seed)) $stop;

    minimum = 'x;
    value = $urandom_range(maximum, minimum);
    if (value > maximum) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
