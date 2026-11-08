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

  logic [7:0] watched = 0;
  int hits = 0;

  always #1 watched = watched + 1;

  initial begin
    #10;
    repeat (3) begin
      @(watched[0] or watched[1] or watched[2] or watched[3]
        or watched[4] or watched[5] or watched[6] or watched[7]);
      ++hits;
      #0;
    end
    `checkd(hits, 3);
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
