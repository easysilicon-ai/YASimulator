// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Four-state edge and change triggers on expressions (lowered through temporaries the trigger
// computes itself) are skipped while none of their variables was written.  Every write, including
// X/Z transitions, must still wake the processes waiting on them.

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  // Enough lanes to fill whole trigger words with four-state expression triggers
  localparam int LANES = 70;
  logic clk = 1'b0;
  logic [LANES-1:0] en = '0;
  logic [4*LANES-1:0] x = '0;
  logic [4*LANES-1:0] y = '0;

  int gated_pos[LANES];
  int gated_neg[LANES];
  int sum_changes[LANES];
  int mix_pos[LANES];

  for (genvar i = 0; i < LANES; ++i) begin : g_lane
    initial begin
      gated_pos[i] = 0;
      gated_neg[i] = 0;
      sum_changes[i] = 0;
      mix_pos[i] = 0;
    end
    always @(posedge (clk & en[i])) gated_pos[i]++;
    always @(negedge (clk | en[i])) gated_neg[i]++;
    always @(x[4*i+:4] + y[4*i+:4]) sum_changes[i]++;
    always @(posedge (x[4*i] ^ y[4*i+1])) mix_pos[i]++;
  end

  initial begin
    #1 en = '1;
    repeat (4) begin
      #1 clk = 1'b1;
      #1 clk = 1'b0;
    end
    #1 en = 'x;
    #1 clk = 1'b1;
    #1 clk = 1'b0;
    #1 en = '0;
    #1 clk = 1'bz;
    #1 clk = 1'b0;
    #1 x = {LANES{4'h1}};
    #1 y = {LANES{4'h2}};
    #1 x = 'x;
    #1 y = '0;
    #1 x = {LANES{4'h3}};
    #1 y = {LANES{4'bz010}};
    #1 x <= '0;
    #1 y <= '0;
    #1;
    for (int k = 0; k < LANES; ++k) begin
      `checkd(gated_pos[k], 5);
      `checkd(gated_neg[k], 4);
      `checkd(sum_changes[k], 7);
      `checkd(mix_pos[k], 4);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
