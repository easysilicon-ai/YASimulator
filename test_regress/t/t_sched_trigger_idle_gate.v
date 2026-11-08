// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;

  logic dynamic_only = 0;
  logic dynamic_complex = 0;
  logic dynamic_complex_enable = 0;
  logic shared = 0;
  int dynamic_hits = 0;
  int dynamic_complex_hits = 0;
  int shared_dynamic_hits = 0;
  int shared_static_hits = 0;

  always #1 dynamic_only = ~dynamic_only;
  always #1 dynamic_complex = ~dynamic_complex;
  always #1 shared = ~shared;
  always @(posedge shared) ++shared_static_hits;

  initial begin
    // Both signals toggle while no dynamic process is waiting.  Arming the
    // waits must establish a fresh edge baseline rather than consume an old edge.
    #10;
    dynamic_complex_enable = 1;
    fork
      begin @(posedge dynamic_only); ++dynamic_hits; end
      begin @(posedge dynamic_only); ++dynamic_hits; end
      begin @(posedge (dynamic_complex & dynamic_complex_enable)); ++dynamic_complex_hits; end
      begin @(posedge shared); ++shared_dynamic_hits; end
    join
    #0;
    `checkd(dynamic_hits, 2);
    `checkd(dynamic_complex_hits, 1);
    `checkd(shared_dynamic_hits, 1);
    `checkd(shared_static_hits, 6);
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
