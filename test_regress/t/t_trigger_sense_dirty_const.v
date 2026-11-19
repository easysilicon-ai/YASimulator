// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Sense trigger words are skipped while none of their variables was written.  A constant
// lookup table read by a trigger never changes, so it must not prevent skipping, and changes
// of the index must still wake the processes waiting on the looked-up value.

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  // Enough lanes to fill whole trigger words
  localparam int LANES = 70;
  localparam logic [3:0] LUT[8] = '{4'd3, 4'd1, 4'd4, 4'd1, 4'd5, 4'd9, 4'd2, 4'd6};
  logic [2:0] sel[LANES];
  int wakes[LANES];

  for (genvar i = 0; i < LANES; ++i) begin : g_lane
    initial begin
      sel[i] = 0;
      wakes[i] = 0;
    end
    always @(LUT[sel[i]]) wakes[i]++;
  end

  initial begin
    #1 sel[3] = 3'd1;  // 3 -> 1
    #1 sel[3] = 3'd3;  // 1 -> 1: no change
    #1 sel[3] = 3'd4;  // 1 -> 5
    #1;
    for (int k = 0; k < LANES; ++k) begin
      // Every lane wakes once at initialization
      `checkd(wakes[k], (k == 3) ? 3 : 1);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
