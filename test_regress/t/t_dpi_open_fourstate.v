// DESCRIPTION: Verilator: Four-state DPI open arrays preserve X/Z and declared ranges
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0x exp=%0x (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module t;
  logic i_scalar [-1:0];
  logic o_scalar [-1:0];
  logic [1:-2] i_vector [-1:0];
  logic [1:-2] o_vector [-1:0];
  logic [64:0] i_wide [-1:0];
  logic [64:0] o_wide [-1:0];
  logic [64:0] expected_wide;

  import "DPI-C" function void dpi_open_fourstate_scalar(input logic i [],
                                                           output logic o []);
  import "DPI-C" function void dpi_open_fourstate_vector(input logic [1:-2] i [],
                                                           output logic [1:-2] o []);
  import "DPI-C" function void dpi_open_fourstate_wide(input logic [64:0] i [],
                                                         output logic [64:0] o []);
  import "DPI-C" function int dpi_open_fourstate_errors();

  initial begin
    i_scalar[-1] = 1'bx;
    i_scalar[0] = 1'bz;
    i_vector[-1] = 4'b01xz;
    i_vector[0] = 4'bz10x;
    i_wide[-1] = '0;
    i_wide[-1][64] = 1'bz;
    i_wide[-1][33] = 1'bx;
    i_wide[-1][32] = 1'b1;
    i_wide[-1][0] = 1'bx;
    dpi_open_fourstate_scalar(i_scalar, o_scalar);
    dpi_open_fourstate_vector(i_vector, o_vector);
    dpi_open_fourstate_wide(i_wide, o_wide);
    `checkh(o_scalar[-1], 1'bz);
    `checkh(o_scalar[0], 1'bx);
    `checkh(o_vector[-1], 4'bxz10);
    `checkh(o_vector[0], 4'b0z1x);
    expected_wide = '0;
    expected_wide[64] = 1'b1;
    expected_wide[33] = 1'bx;
    expected_wide[32] = 1'bz;
    expected_wide[31] = 1'bx;
    expected_wide[0] = 1'bz;
    `checkh(o_wide[-1], expected_wide);
    `checkh(dpi_open_fourstate_errors(), 0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
