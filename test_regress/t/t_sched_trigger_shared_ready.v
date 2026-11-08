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

  logic duplicate_clk = 0;
  logic shared_clk = 0;
  logic [9:0] alternate = 0;
  int duplicate_hits = 0;
  int shared_hits = 0;

  always #1 duplicate_clk = ~duplicate_clk;
  always #1 shared_clk = ~shared_clk;
  // Keep the alternate triggers live so these waits use distinct schedulers
  // that genuinely share the shared_clk trigger.
  initial #3 alternate = '1;

  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end
  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end
  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end
  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end
  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end
  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end
  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end
  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end
  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end
  initial begin @(posedge duplicate_clk or posedge 1'b0); ++duplicate_hits; end

  initial begin @(posedge shared_clk or posedge alternate[0]); ++shared_hits; end
  initial begin @(posedge shared_clk or posedge alternate[1]); ++shared_hits; end
  initial begin @(posedge shared_clk or posedge alternate[2]); ++shared_hits; end
  initial begin @(posedge shared_clk or posedge alternate[3]); ++shared_hits; end
  initial begin @(posedge shared_clk or posedge alternate[4]); ++shared_hits; end
  initial begin @(posedge shared_clk or posedge alternate[5]); ++shared_hits; end
  initial begin @(posedge shared_clk or posedge alternate[6]); ++shared_hits; end
  initial begin @(posedge shared_clk or posedge alternate[7]); ++shared_hits; end
  initial begin @(posedge shared_clk or posedge alternate[8]); ++shared_hits; end
  initial begin @(posedge shared_clk or posedge alternate[9]); ++shared_hits; end

  initial begin
    #2;
    `checkd(duplicate_hits, 10);
    `checkd(shared_hits, 10);
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
