// DESCRIPTION: Verilator: Bounds retain short unsigned and signed index values
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0);
// verilog_format: on

`timescale 1ns/1ps
module t;
  int values3[3] = '{11,22,33};
  int values4[4] = '{41,42,43,44};
  int writes3[3] = '{0,0,0};
  int tiny_writes[4] = '{0,0,0,0};
  int writes4[4] = '{0,0,0,0};
  bit small_unsigned;
  logic signed [0:0] tiny_signed;
  logic signed [1:0] small_signed;
  int read3;
  int tiny_read4;
  int read4;
  int expected0 = 0;
  int expected1 = 0;
  int expected_tiny = 0;
  always_comb begin
    read3 = values3[small_unsigned];
    tiny_read4 = values4[tiny_signed];
    read4 = values4[small_signed];
  end
  initial begin
    for (int step = 0; step < 4; ++step) begin
      small_unsigned = 1'(step);
      tiny_signed = 1'(step);
      small_signed = 2'(step);
      #1;
      `checkh(read3, ((step & 1) != 0) ? 22 : 11);
      `checkh(tiny_read4, ((step & 1) != 0) ? 0 : 41);
      `checkh(read4, step < 2 ? 41+step : 0);
      writes3[small_unsigned] = 100+step;
      tiny_writes[tiny_signed] = 300+step;
      writes4[small_signed] = 200+step;
      if ((step & 1) != 0) expected1=100+step;
      else begin
        expected0=100+step;
        expected_tiny=300+step;
      end
      #1;
      `checkh(writes3[0], expected0);
      `checkh(writes3[1], expected1);
      `checkh(writes3[2], 0);
      `checkh(tiny_writes[0], expected_tiny);
      `checkh(tiny_writes[1], 0);
      `checkh(tiny_writes[2], 0);
      `checkh(tiny_writes[3], 0);
      `checkh(writes4[0], 200);
      `checkh(writes4[1], step == 0 ? 0 : 201);
      `checkh(writes4[2], 0);
      `checkh(writes4[3], 0);
    end
`ifdef CHECK_XZ
    small_signed='x;
    tiny_signed='z;
    #1;
    `checkh(read4, 0);
    `checkh(tiny_read4, 0);
    writes4[small_signed]=999;
    tiny_writes[tiny_signed]=999;
    #1;
    `checkh(writes4[0], 200);
    `checkh(writes4[1], 201);
    `checkh(tiny_writes[0], expected_tiny);
`endif
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
