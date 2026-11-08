// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module helper;
  task automatic fill(ref bit [9:0] data[16]);
    data[15] = 10'h155;
  endtask
endmodule

module t;
  localparam int NUM_LANES = 32;
  bit [9:0] data[NUM_LANES / 2];
  helper helper_i();

  initial begin
    helper_i.fill(data);
    if (data[15] != 10'h155) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
