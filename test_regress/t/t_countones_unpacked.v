// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit [2:0] values[4];

  initial begin
    values[0] = 3'b101;
    values[1] = 3'b111;
    values[2] = 3'b000;
    values[3] = 3'b010;
    if ($countones(values) != 6) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
