// DESCRIPTION: Verilator: Four-state hierarchical force and release
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%b exp=%b\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module dut;
  logic [3:0] data = 4'b0011;
endmodule

module t;
  dut dut_i();

  initial begin
    `checkh(dut_i.data, 4'b0011);

    force dut_i.data = 4'bx1z0;
    `checkh(dut_i.data, 4'bx1z0);
    dut_i.data = 4'b1010;
    `checkh(dut_i.data, 4'bx1z0);
    release dut_i.data;
    `checkh(dut_i.data, 4'bx1z0);

    dut_i.data = 4'b0101;
    force dut_i.data[2:1] = 2'bzx;
    `checkh(dut_i.data, 4'b0zx1);
    release dut_i.data[2:1];
    `checkh(dut_i.data, 4'b0zx1);
    dut_i.data = 4'b1010;
    `checkh(dut_i.data, 4'b1010);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
