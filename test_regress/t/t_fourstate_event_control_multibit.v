// DESCRIPTION: Verilator: Four-state multi-bit value change event control
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;

  logic enable = 0;
  logic [4:0] select = 0;
  int hits_a = 0;
  int hits_b = 0;

  initial forever begin
    @(enable or select);
    ++hits_a;
  end

  initial forever begin
    @(enable or select);
    ++hits_b;
  end

  initial begin
    #1;
    enable = 1;
    #0;
    // Only bit 2 changes. A scalar LSB test of the XOR incorrectly misses this event.
    select = 5'd4;
    #1;
    `checkd(hits_a, 2);
    `checkd(hits_b, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
