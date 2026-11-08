// DESCRIPTION: Verilator: Two-state output drives a four-state packed selection
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module BitOutput(output bit [1:0] value);
  assign value = 2'b10;
endmodule

module t;
  wire logic [3:0] result;

  BitOutput child(.value(result[2:1]));

  initial begin
    #1;
    if (result !== 4'bz10z) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
